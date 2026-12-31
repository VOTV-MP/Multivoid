//! PelBot, the project's Discord bot, as a library: `run` is the whole bot, so that a test can
//! run it against a false Discord. The program, `main.rs`, is its start only. What the bot does
//! and how it is run is in the README beside this crate.

mod ai_answer;
mod ai_question;
mod bot;
mod bug_pointer;
mod clock;
mod code_answer;
mod code_finder;
mod code_table;
mod commands;
mod desk;
mod endpoints;
mod faq_answer;
mod faq_guess;
mod faq_page;
mod faq_question;
mod faq_reader;
mod foreign_text;
mod games;
mod limits;
mod list_source;
mod recent;
mod register;
mod rest_error;
mod secret;
pub mod settings;
mod start_notice;
pub mod texts;

pub use bot::run;
pub use clock::Clock;
pub use desk::list_answer;
pub use endpoints::{Endpoints, StandIn};

/// The exit on which the unit does not start the bot again.
const EXIT_CONFIG: i32 = 78;

/// Why the bot cannot go on. Only a person can cure it.
#[derive(Debug, PartialEq)]
pub struct Fatal(pub String);

/// A fatal end: one line, and the unit leaves the bot down.
pub fn stop(why: &str) -> ! {
    eprintln!("PelBot: {why}; stopped");
    std::process::exit(EXIT_CONFIG)
}

/// The one crypto provider, before any TLS client is built.
pub fn install_crypto() -> Result<(), Fatal> {
    // rustls calls `ring` the old one for having no post-quantum key exchange; the other
    // provider would bring aws-lc.
    #[allow(deprecated)]
    let provider = rustls::crypto::ring::default_provider();
    provider
        .install_default()
        .map_err(|_| Fatal("a second crypto provider was installed".to_string()))
}
