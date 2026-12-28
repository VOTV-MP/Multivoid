//! The bot at work: the gateway's loop, in which an event comes in, `commands`, `code_answer` or
//! `ai_answer` says what to do, and the desk sends it.

use crate::ai_answer::AiAnswers;
use crate::bug_pointer::BugPointer;
use crate::code_answer::{CodeAnswers, Heard, Rooms};
use crate::code_table::CodeTable;
use crate::commands::{Action, Ask, Commands};
use crate::desk::Desk;
use crate::list_source::ListSource;
use crate::rest_error::Refused;
use crate::settings::Settings;
use crate::{register, start_notice, Endpoints, Fatal};
use std::sync::Arc;
use std::time::{Duration, Instant};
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

    let mut shard = Shard::with_config(ShardId::ONE, config.build());
    let wanted = EventTypeFlags::INTERACTION_CREATE | EventTypeFlags::MESSAGE_CREATE;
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
            item = shard.next_event(wanted) => match item {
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
                    hear(&desk, &mut codes, &mut ai, &event, clock.now());
                }
                Some(Ok(_)) => {}
            },
            _ = hour.tick() => eprintln!("PelBot: {} commands in the last hour", commands.take_asked()),
        }
    }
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

/// One message: an answer only where one is due, and a code goes before the question about AI.
fn hear(
    desk: &Arc<Desk>,
    codes: &mut CodeAnswers,
    ai: &mut AiAnswers,
    message: &Message,
    now: Instant,
) {
    let heard = Heard::of(message);
    let (room, to) = (message.channel_id, message.id);
    if let Some(answer) = codes.on_message(&heard, now) {
        desk.reply_to(room, to, answer.0, None);
    } else if let Some(answer) = ai.on_message(&heard, now) {
        desk.reply_to(room, to, answer.text.to_string(), answer.picture);
    }
}
