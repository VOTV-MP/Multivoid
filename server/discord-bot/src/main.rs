//! PelBot's program: the settings, the start, and the gateway's loop, in which an event comes
//! in, `commands` says what to do and one answer goes out. What it does and how it is run is in
//! the README beside this crate.

mod commands;
mod foreign_text;
mod games;
mod limits;
mod list_source;
mod register;
mod rest_error;
mod secret;
mod settings;
mod start_notice;
mod texts;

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
use twilight_model::channel::message::{AllowedMentions, MessageFlags};
use twilight_model::gateway::CloseCode;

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
    /// Answers that wait for the list.
    work: Arc<Semaphore>,
    /// "Slow down" answers on their way out.
    refusals: Arc<Semaphore>,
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
    let http = Client::builder()
        .token(settings.token.expose().to_string())
        .default_allowed_mentions(AllowedMentions::default())
        // A 401 on an interaction's own address says nothing about the bot's token, so it must
        // not mark the token bad for every later call.
        .remember_invalid_token(false)
        .build();
    let desk = Arc::new(Desk {
        http,
        list: list_of(settings.list_url),
        work: Arc::new(Semaphore::new(AT_ONCE)),
        refusals: Arc::new(Semaphore::new(AT_ONCE)),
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

    let config = ConfigBuilder::new(settings.token.expose().to_string(), Intents::empty()).build();
    let mut shard = Shard::with_config(ShardId::ONE, config);
    let mut commands = Commands::new(settings.guilds.iter().map(|g| g.get()).collect());
    let mut hour = tokio::time::interval_at(tokio::time::Instant::now() + HOUR, HOUR);
    loop {
        tokio::select! {
            item = shard.next_event(EventTypeFlags::INTERACTION_CREATE) => match item {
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
    let refusal = match commands.answer(&ask, Instant::now()) {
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
            Err(_) => texts::SLOW.get(lang),
        },
    };
    // Past this many on their way out, the asker hears nothing: a flood costs no more than that.
    let Ok(permit) = desk.refusals.clone().try_acquire_owned() else {
        return;
    };
    let desk = desk.clone();
    tokio::spawn(async move {
        let _permit = permit;
        let request = desk.http.interaction(interaction.application_id);
        let response = commands::say(refusal);
        if let Err(error) = request
            .create_response(interaction.id, &interaction.token, &response)
            .await
        {
            eprintln!("PelBot: refusing a command: {}", Failure::of(&error));
        }
    });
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
    if let Err(error) = request
        .update_response(&interaction.token)
        .content(Some(&text))
        .allowed_mentions(Some(&AllowedMentions::default()))
        .flags(MessageFlags::SUPPRESS_EMBEDS)
        .await
    {
        eprintln!("PelBot: giving the list: {}", Failure::of(&error));
    }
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
