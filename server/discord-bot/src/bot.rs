//! The bot at work: the gateway's loop, in which an event comes in, `commands` or one of the
//! `_answer` modules says what to do, and the desk sends it.

use crate::ai_answer::AiAnswers;
use crate::bug_pointer::BugPointer;
use crate::code_answer::{CodeAnswers, Heard, Rooms};
use crate::code_table::CodeTable;
use crate::commands::{Action, Ask, Commands};
use crate::desk::Desk;
use crate::faq_answer::FaqAnswers;
use crate::faq_question::Questions;
use crate::faq_reader::{self, Page};
use crate::list_source::ListSource;
use crate::rest_error::Refused;
use crate::settings::Settings;
use crate::{register, start_notice, Endpoints, Fatal};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::mpsc;
use twilight_gateway::error::ReceiveMessageErrorType;
use twilight_gateway::{
    ConfigBuilder, Event, EventTypeFlags, Intents, Shard, ShardId, StreamExt as _,
};
use twilight_http::Client;
use twilight_model::application::interaction::Interaction;
use twilight_model::channel::message::{AllowedMentions, Message};
use twilight_model::gateway::CloseCode;

const HOUR: Duration = Duration::from_secs(3600);

/// The whole bot. It comes back only with what it cannot go on after.
pub async fn run(settings: Settings, endpoints: Endpoints) -> Fatal {
    eprintln!("PelBot: starting, version {}", env!("CARGO_PKG_VERSION"));
    if let Some(webhook) = settings.trial_webhook {
        eprintln!(
            "PelBot: TRIAL: webhook {webhook} is answered as a person. For a demo server only."
        );
    }
    let Endpoints { clock, stand_in } = endpoints;
    let token = settings.token.expose().to_string();

    let mut http = Client::builder()
        .token(token.clone())
        .default_allowed_mentions(AllowedMentions::default())
        // A 401 on an interaction's own address says nothing about the bot's token, so it must
        // not mark the token bad for every later call.
        .remember_invalid_token(false);
    let mut config = ConfigBuilder::new(token, Intents::GUILD_MESSAGES | Intents::MESSAGE_CONTENT);
    let mut list_url = settings.list_url;
    let plain = stand_in.is_some();
    if let Some(stand_in) = stand_in {
        http = http.proxy(stand_in.rest, true);
        config = config.proxy_url(stand_in.gateway);
        list_url = stand_in.list;
    }
    let Some(list) = ListSource::new(list_url, clock.clone(), plain) else {
        return Fatal("no TLS client could be built".to_string());
    };

    let Some(table) = CodeTable::built_in() else {
        return Fatal("the code table is broken".to_string());
    };
    let table = Arc::new(table);
    let Some(questions) = Questions::built_in() else {
        return Fatal("the table of questions is broken".to_string());
    };
    let rooms = Rooms {
        guilds: settings.guilds.iter().map(|g| g.get()).collect(),
        trial_webhook: settings.trial_webhook,
        quiet: settings.quiet_rooms,
        quiet_roles: settings.quiet_roles,
        russian: settings.ru_rooms,
    };
    let pointer = BugPointer::new(&rooms, table.clone());
    let answered = pointer.answered();
    let mut commands = Commands::new(rooms.guilds.clone(), table.clone(), pointer);
    let rooms = Arc::new(rooms);
    let mut codes = CodeAnswers::new(rooms.clone(), table);
    let mut faq = FaqAnswers::new(rooms.clone(), questions, settings.question_rooms);
    let mut ai = AiAnswers::new(rooms, settings.ai_pictures);
    let desk = Desk::new(http.build(), list, answered);

    // Beside the gateway: no network at the start holds nothing else up.
    let start = desk.clone();
    let (guilds, notice_room) = (settings.guilds, settings.notice_room);
    let state_dir = settings.state_dir;
    let start_clock = clock.clone();
    let mut starting = tokio::spawn(async move {
        register::register(&start.http, &guilds, &start_clock).await?;
        if let Some(room) = notice_room {
            let state = state_dir.as_deref();
            start_notice::send(&start.http, room, state, &start_clock).await?;
        }
        Ok::<(), Refused>(())
    });
    let mut started = false;

    let faq_rooms = settings.faq_rooms;
    let (faq_changed, changed) = mpsc::channel::<()>(1);
    let (read, mut faq_read) = mpsc::channel::<Page>(1);
    let (reader, reader_clock, its_rooms) = (desk.clone(), clock.clone(), faq_rooms.clone());
    let mut reading = tokio::spawn(async move {
        faq_reader::keep_reading(&reader.http, &its_rooms, &reader_clock, changed, read).await
    });
    let mut reads = true;

    let mut shard = Shard::with_config(ShardId::ONE, config.build());
    let wanted = EventTypeFlags::INTERACTION_CREATE
        | EventTypeFlags::MESSAGE_CREATE
        | EventTypeFlags::MESSAGE_UPDATE
        | EventTypeFlags::MESSAGE_DELETE
        | EventTypeFlags::MESSAGE_DELETE_BULK
        | EventTypeFlags::READY;
    let mut hour = tokio::time::interval_at(tokio::time::Instant::now() + HOUR, HOUR);
    loop {
        tokio::select! {
            outcome = &mut starting, if !started => {
                started = true;
                match outcome {
                    Ok(Ok(())) => {}
                    Ok(Err(Refused)) => return Fatal("Discord refused the token".to_string()),
                    Err(_) => eprintln!("PelBot: the start's task broke off"),
                }
            }
            outcome = &mut reading, if reads => {
                reads = false;
                match outcome {
                    Ok(Ok(())) => {}
                    Ok(Err(Refused)) => return Fatal("Discord refused the token".to_string()),
                    Err(_) => eprintln!("PelBot: the reading of the FAQ broke off"),
                }
            }
            Some(page) = faq_read.recv() => faq.read(page),
            item = shard.next_event(wanted) => { if let Some(Ok(event)) = &item {
                if may_change_the_faq(event, &faq_rooms) {
                    // One word already waiting covers this change too.
                    let _ = faq_changed.try_send(());
                }
            }
            match item {
                // The library resumes and waits longer after each failure by itself.
                None => return Fatal("the gateway closed the connection for good".to_string()),
                Some(Err(error)) => eprintln!("PelBot: gateway: {}", match error.kind() {
                    ReceiveMessageErrorType::Reconnect => "could not connect",
                    ReceiveMessageErrorType::Deserializing { .. } => "an event could not be read",
                    _ => "a message could not be read",
                }),
                Some(Ok(Event::GatewayClose(Some(frame))))
                    if CloseCode::try_from(frame.code).is_ok_and(|c| !c.can_reconnect()) =>
                {
                    return Fatal(format!("the gateway closed with code {}", frame.code))
                }
                Some(Ok(Event::InteractionCreate(event))) => {
                    take(&desk, &mut commands, event.0, clock.now());
                }
                Some(Ok(Event::MessageCreate(event))) => {
                    hear(&desk, &mut codes, &mut faq, &mut ai, &event, clock.now());
                }
                Some(Ok(_)) => {}
            }}
            _ = hour.tick() => eprintln!("PelBot: {} commands in the last hour", commands.take_asked()),
        }
    }
}

/// Whether the FAQ may read otherwise after this event: a message in one of its rooms, or a new
/// session, before which anything could have changed unseen.
fn may_change_the_faq(event: &Event, faq_rooms: &[u64]) -> bool {
    let room = match event {
        Event::Ready(_) => return true,
        Event::MessageCreate(message) => message.channel_id,
        Event::MessageUpdate(message) => message.channel_id,
        Event::MessageDelete(message) => message.channel_id,
        Event::MessageDeleteBulk(messages) => messages.channel_id,
        _ => return false,
    };
    faq_rooms.contains(&room.get())
}

/// One interaction: what to do is decided here, and the desk does it.
fn take(desk: &Arc<Desk>, commands: &mut Commands, interaction: Interaction, now: Instant) {
    match commands.answer(&Ask::of(&interaction), now) {
        Action::Ignore => {}
        Action::Say(text) => desk.say(interaction, text),
        Action::NeedList(lang) => desk.give_list(interaction, lang),
        Action::Point(pointing) => desk.point(interaction, pointing),
    }
}

/// One message: one answer at most, and a code goes before the FAQ, the FAQ before the question
/// about AI.
fn hear(
    desk: &Arc<Desk>,
    codes: &mut CodeAnswers,
    faq: &mut FaqAnswers,
    ai: &mut AiAnswers,
    message: &Message,
    now: Instant,
) {
    let heard = Heard::of(message);
    let (room, to) = (message.channel_id, message.id);
    if let Some(answer) = codes.on_message(&heard, now) {
        desk.reply_to(room, to, answer.0, None);
    } else if let Some(answer) = faq.on_message(&heard, now) {
        desk.reply_to(room, to, answer, None);
    } else if let Some(answer) = ai.on_message(&heard, now) {
        desk.reply_to(room, to, answer.text.to_string(), answer.picture);
    }
}
