//! PelBot's program: the settings, the start, and the gateway's loop, in which an event comes
//! in, `commands` or `code_answer` says what to do and one answer goes out. What it does and
//! how it is run is in the README beside this crate.

mod bug_pointer;
mod code_answer;
mod code_finder;
mod code_table;
mod commands;
mod foreign_text;
mod games;
mod limits;
mod list_source;
mod recent;
mod register;
mod rest_error;
mod secret;
mod settings;
mod start_notice;
mod texts;

use crate::bug_pointer::{Answered, BugPointer};
use crate::code_answer::{CodeAnswers, Heard, Rooms};
use crate::code_table::CodeTable;
use crate::commands::{Action, Ask, Commands};
use crate::list_source::ListSource;
use crate::rest_error::Failure;
use crate::settings::Settings;
use crate::texts::Lang;
use hyper::Uri;
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::Semaphore;
use twilight_gateway::error::ReceiveMessageErrorType;
use twilight_gateway::{
    ConfigBuilder, Event, EventTypeFlags, Intents, Shard, ShardId, StreamExt as _,
};
use twilight_http::Client;
use twilight_model::application::interaction::Interaction;
use twilight_model::channel::message::{AllowedMentions, Message, MessageFlags};
use twilight_model::gateway::CloseCode;
use twilight_model::id::marker::{ChannelMarker, MessageMarker};
use twilight_model::id::Id;

/// Answers being worked on at once; the next one is told the bot is busy.
const AT_ONCE: usize = 16;
const HOUR: Duration = Duration::from_secs(3600);
/// The exit on which the unit does not start the bot again: only a person can cure it.
const EXIT_CONFIG: i32 = 78;

/// A fatal end: one line, and the unit leaves the bot down.
pub fn stop(why: &str) -> ! {
    eprintln!("PelBot: {why}; stopped");
    std::process::exit(EXIT_CONFIG)
}

/// What the answers' tasks share.
struct Desk {
    http: Client,
    list: ListSource,
    /// Answers that take longer than Discord waits: the list, a post.
    work: Arc<Semaphore>,
    /// Answers given at once, on their way out: a code, "slow down".
    at_once: Arc<Semaphore>,
    /// Replies to messages on their way out.
    replies: Arc<Semaphore>,
    /// The messages already pointed to GitHub.
    answered: Answered,
}

fn main() {
    keep_memory_private();
    // The one crypto provider, before any TLS client is built. rustls calls `ring` the old one
    // for having no post-quantum key exchange; the other provider would bring aws-lc.
    #[allow(deprecated)]
    let provider = rustls::crypto::ring::default_provider();
    if provider.install_default().is_err() {
        stop("a second crypto provider was installed");
    }
    // Few threads: the unit allows few, and only name lookups leave the main one.
    let runtime = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .max_blocking_threads(4)
        .build()
        .unwrap_or_else(|_| stop("the runtime could not be built"));

    let env = |name: &str| std::env::var(name).ok();
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        [] => match settings::load(env) {
            Ok(settings) => runtime.block_on(serve(settings)),
            Err(fault) => stop(&fault.to_string()),
        },
        ["--print-list", lang @ ("en" | "ru")] => {
            let url = settings::list_url(env).unwrap_or_else(|fault| stop(&fault.to_string()));
            let lang = Lang::from_locale(Some(lang));
            let text = runtime.block_on(async { list_text(&list_of(url), lang).await });
            println!("{text}");
        }
        _ => {
            eprintln!("usage: coop-discord-bot [--print-list en|ru]");
            std::process::exit(64);
        }
    }
}

fn list_of(url: Uri) -> ListSource {
    ListSource::new(url).unwrap_or_else(|| stop("no TLS client could be built"))
}

async fn serve(settings: Settings) {
    eprintln!("PelBot: starting, version {}", env!("CARGO_PKG_VERSION"));
    if let Some(webhook) = settings.trial_webhook {
        eprintln!(
            "PelBot: TRIAL: webhook {webhook} is answered as a person. For a demo server only."
        );
    }
    let http = Client::builder()
        .token(settings.token.expose().to_string())
        .default_allowed_mentions(AllowedMentions::default())
        // A 401 on an interaction's own address says nothing about the bot's token, so it must
        // not mark the token bad for every later call.
        .remember_invalid_token(false)
        .build();
    let table = CodeTable::built_in().unwrap_or_else(|| stop("the code table is broken"));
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
    let mut codes = CodeAnswers::new(rooms, table);
    let desk = Arc::new(Desk {
        http,
        list: list_of(settings.list_url),
        work: Arc::new(Semaphore::new(AT_ONCE)),
        at_once: Arc::new(Semaphore::new(AT_ONCE)),
        replies: Arc::new(Semaphore::new(AT_ONCE)),
        answered,
    });

    // Beside the gateway: no network at the start holds nothing else up.
    let start = desk.clone();
    let guilds = settings.guilds.clone();
    tokio::spawn(async move {
        register::register(&start.http, &guilds).await;
        if let Some(room) = settings.notice_room {
            start_notice::send(&start.http, room, settings.state_dir.as_deref()).await;
        }
    });

    let intents = Intents::GUILD_MESSAGES | Intents::MESSAGE_CONTENT;
    let config = ConfigBuilder::new(settings.token.expose().to_string(), intents).build();
    let mut shard = Shard::with_config(ShardId::ONE, config);
    let wanted = EventTypeFlags::INTERACTION_CREATE | EventTypeFlags::MESSAGE_CREATE;
    let mut hour = tokio::time::interval_at(tokio::time::Instant::now() + HOUR, HOUR);
    loop {
        tokio::select! {
            item = shard.next_event(wanted) => match item {
                // The library resumes and waits longer after each failure by itself.
                None => stop("the gateway closed the connection for good"),
                Some(Err(error)) => eprintln!("PelBot: gateway: {}", match error.kind() {
                    ReceiveMessageErrorType::Reconnect => "could not connect",
                    ReceiveMessageErrorType::Deserializing { .. } => "an event could not be read",
                    _ => "a message could not be read",
                }),
                Some(Ok(Event::GatewayClose(Some(frame))))
                    if CloseCode::try_from(frame.code).is_ok_and(|c| !c.can_reconnect()) =>
                {
                    stop(&format!("the gateway closed with code {}", frame.code))
                }
                Some(Ok(Event::InteractionCreate(event))) => {
                    take(&desk, &mut commands, event.0);
                }
                Some(Ok(Event::MessageCreate(event))) => hear(&desk, &mut codes, &event),
                Some(Ok(_)) => {}
            },
            _ = hour.tick() => eprintln!("PelBot: {} commands in the last hour", commands.take_asked()),
        }
    }
}

/// One interaction: what to do is decided here and done in a task of its own, so the gateway's
/// loop waits for nothing.
fn take(desk: &Arc<Desk>, commands: &mut Commands, interaction: Interaction) {
    let ask = Ask::of(&interaction);
    let said = match commands.answer(&ask, Instant::now()) {
        Action::Ignore => return,
        Action::Say(text) => text,
        Action::NeedList(lang) => match desk.work.clone().try_acquire_owned() {
            Ok(permit) => {
                let desk = desk.clone();
                tokio::spawn(async move {
                    let _permit = permit;
                    answer_with_list(&desk, &interaction, lang).await;
                });
                return;
            }
            Err(_) => texts::SLOW.get(lang).to_string(),
        },
        Action::Point {
            room,
            message,
            text,
            lang,
        } => match desk.work.clone().try_acquire_owned() {
            Ok(permit) => {
                let desk = desk.clone();
                let pointing = Pointing {
                    room: Id::new(room),
                    message: Id::new(message),
                    text,
                    lang,
                };
                tokio::spawn(async move {
                    let _permit = permit;
                    point_to_github(&desk, &interaction, pointing).await;
                });
                return;
            }
            Err(_) => {
                desk.answered.forget(message);
                texts::SLOW.get(lang).to_string()
            }
        },
    };
    // Past this many on their way out, the asker hears nothing: a flood costs no more than that.
    let Ok(permit) = desk.at_once.clone().try_acquire_owned() else {
        return;
    };
    let desk = desk.clone();
    tokio::spawn(async move {
        let _permit = permit;
        let request = desk.http.interaction(interaction.application_id);
        let response = commands::say(&said);
        if let Err(error) = request
            .create_response(interaction.id, &interaction.token, &response)
            .await
        {
            eprintln!("PelBot: answering a command: {}", Failure::of(&error));
        }
    });
}

/// A reply under a message. It pings nobody, shows no link preview, and is sent as a plain
/// message if the one it answers is gone by now.
async fn reply(
    http: &Client,
    room: Id<ChannelMarker>,
    to: Id<MessageMarker>,
    text: &str,
) -> Result<(), Failure> {
    let mentions = AllowedMentions::default();
    http.create_message(room)
        .content(text)
        .reply(to)
        .fail_if_not_exists(false)
        .flags(MessageFlags::SUPPRESS_EMBEDS)
        .allowed_mentions(Some(&mentions))
        .await
        .map(|_| ())
        .map_err(|error| Failure::of(&error))
}

/// One message: an answer only where `code_answer` finds one is due.
fn hear(desk: &Arc<Desk>, codes: &mut CodeAnswers, message: &Message) {
    let Some(answer) = codes.on_message(&Heard::of(message), Instant::now()) else {
        return;
    };
    let Ok(permit) = desk.replies.clone().try_acquire_owned() else {
        return;
    };
    let (desk, room, to) = (desk.clone(), message.channel_id, message.id);
    tokio::spawn(async move {
        let _permit = permit;
        if let Err(failure) = reply(&desk.http, room, to, &answer.0).await {
            eprintln!("PelBot: answering a message: {failure}");
        }
    });
}

/// The words to post under a tapped message, and whose answer follows them.
struct Pointing {
    room: Id<ChannelMarker>,
    message: Id<MessageMarker>,
    text: &'static str,
    /// The language of the one who tapped.
    lang: Lang,
}

/// The one who tapped is told "thinking" first, since a post can take longer than Discord
/// waits; then whether it went out.
async fn point_to_github(desk: &Desk, interaction: &Interaction, pointing: Pointing) {
    let message = pointing.message.get();
    let request = desk.http.interaction(interaction.application_id);
    if let Err(error) = request
        .create_response(interaction.id, &interaction.token, &commands::later())
        .await
    {
        eprintln!("PelBot: answering a command: {}", Failure::of(&error));
        desk.answered.forget(message);
        return;
    }
    let (room, to) = (pointing.room, pointing.message);
    let told = match reply(&desk.http, room, to, pointing.text).await {
        Ok(()) => texts::DONE,
        Err(failure) => {
            eprintln!("PelBot: answering a message: {failure}");
            desk.answered.forget(message);
            texts::CANNOT_WRITE
        }
    };
    complete(desk, interaction, told.get(pointing.lang)).await;
}

/// The text in the place of "thinking".
async fn complete(desk: &Desk, interaction: &Interaction, text: &str) {
    if let Err(error) = desk
        .http
        .interaction(interaction.application_id)
        .update_response(&interaction.token)
        .content(Some(text))
        .allowed_mentions(Some(&AllowedMentions::default()))
        .flags(MessageFlags::SUPPRESS_EMBEDS)
        .await
    {
        eprintln!("PelBot: completing an answer: {}", Failure::of(&error));
    }
}

/// "Thinking" at once, since Discord waits only three seconds; then the list, and the text in
/// its place.
async fn answer_with_list(desk: &Desk, interaction: &Interaction, lang: Lang) {
    let request = desk.http.interaction(interaction.application_id);
    let later = commands::later();
    if let Err(error) = request
        .create_response(interaction.id, &interaction.token, &later)
        .await
    {
        eprintln!("PelBot: answering a command: {}", Failure::of(&error));
        return;
    }
    let text = list_text(&desk.list, lang).await;
    complete(desk, interaction, &text).await;
}

async fn list_text(list: &ListSource, lang: Lang) -> String {
    match list.list().await {
        Some(games) => games::render(&games, lang),
        None => texts::SILENT.get(lang).to_string(),
    }
}

/// No core dump and no reading by another process of the same account: the memory holds the token.
#[cfg(target_os = "linux")]
fn keep_memory_private() {
    use std::ffi::{c_int, c_ulong};
    extern "C" {
        fn prctl(option: c_int, ...) -> c_int;
    }
    const PR_SET_DUMPABLE: c_int = 4;
    let off: c_ulong = 0;
    // SAFETY: PR_SET_DUMPABLE takes one integer argument and touches no memory of ours.
    if unsafe { prctl(PR_SET_DUMPABLE, off) } != 0 {
        eprintln!("PelBot: the process could not be made undumpable");
    }
}

#[cfg(not(target_os = "linux"))]
fn keep_memory_private() {}
