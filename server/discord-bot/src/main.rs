//! PelBot's program: the start only. It reads the environment and hands over to the library,
//! which ends only when a person is needed.

use coop_discord_bot::settings;
use coop_discord_bot::{install_crypto, list_answer, run, stop, Endpoints};

fn main() {
    keep_memory_private();
    if let Err(fatal) = install_crypto() {
        stop(&fatal.0);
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
            Ok(settings) => {
                let fatal = runtime.block_on(run(settings, Endpoints::default()));
                stop(&fatal.0)
            }
            Err(fault) => stop(&fault.to_string()),
        },
        ["--print-list", lang @ ("en" | "ru")] => {
            let url = settings::list_url(env).unwrap_or_else(|fault| stop(&fault.to_string()));
            match runtime.block_on(list_answer(url, lang)) {
                Ok(text) => println!("{text}"),
                Err(fatal) => stop(&fatal.0),
            }
        }
        _ => {
            eprintln!("usage: coop-discord-bot [--print-list en|ru]");
            std::process::exit(64);
        }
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
