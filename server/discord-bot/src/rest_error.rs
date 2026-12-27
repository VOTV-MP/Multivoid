//! How a call to Discord is made, one call one attempt; what a failed one was, in the bot's own
//! words; and the calls of the start that are tried again until Discord is reached. A library's
//! error text, a body and an address are never printed.

use crate::clock::Clock;
use std::fmt;
use std::future::{Future, IntoFuture};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;
use twilight_http::error::{Error, ErrorType};
use twilight_http::response::{Response, ResponseFuture};

const FIRST_WAIT: Duration = Duration::from_secs(5);
const LONGEST_WAIT: Duration = Duration::from_secs(300);
/// The wait after a 429: the library gives no Retry-After with one.
const LIMITED_WAIT: Duration = Duration::from_secs(60);

#[derive(Debug, PartialEq)]
pub enum Failure {
    /// Discord refused the bot's token.
    Refused,
    /// A 429: Discord says to wait.
    Limited,
    Status(u16),
    /// No answer of Discord's was read: the network, a timeout, a proxy's error page.
    Unread(&'static str),
    /// The request could not be made at all.
    Unbuilt,
}

impl Failure {
    pub fn of(error: &Error) -> Failure {
        match error.kind() {
            ErrorType::Unauthorized => Failure::Refused,
            ErrorType::Response { status, .. } if status.get() == 401 => Failure::Refused,
            ErrorType::Response { status, .. } => Failure::Status(status.get()),
            ErrorType::Parsing { .. } => Failure::Unread("an answer that could not be read"),
            ErrorType::RequestTimedOut => Failure::Unread("no answer in time"),
            ErrorType::RequestError => Failure::Unread("not reached"),
            // Only the one-attempt check of `once` cancels a request, and only after a 429.
            ErrorType::RequestCanceled => Failure::Limited,
            _ => Failure::Unbuilt,
        }
    }

    /// Whether trying the same call again can only end the same way.
    fn lasting(&self) -> bool {
        match self {
            Failure::Refused | Failure::Unbuilt => true,
            Failure::Status(status) => *status < 500,
            Failure::Limited | Failure::Unread(_) => false,
        }
    }
}

impl fmt::Display for Failure {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Failure::Refused => f.write_str("status 401"),
            Failure::Limited => f.write_str("status 429"),
            Failure::Status(status) => write!(f, "status {status}"),
            Failure::Unread(what) => f.write_str(what),
            Failure::Unbuilt => f.write_str("the request could not be made"),
        }
    }
}

/// One call, one attempt. The library sends a request that met a 429 again by itself, at once and
/// for ever when the answer names no bucket; this check before each sending lets the first
/// through and no other. Every call to Discord goes through here.
pub async fn once<T: Unpin>(
    call: impl IntoFuture<IntoFuture = ResponseFuture<T>>,
) -> Result<Response<T>, Failure> {
    let mut sending = call.into_future();
    let sent = AtomicBool::new(false);
    sending.set_pre_flight(move || !sent.swap(true, Ordering::Relaxed));
    sending.await.map_err(|error| Failure::of(&error))
}

/// Discord refused the bot's token: nothing the bot can do will change that.
#[derive(Debug, PartialEq)]
pub struct Refused;

/// Run a call of the start with growing waits until it is answered. A refused token is given
/// back as such; another lasting refusal is logged and gives `None`.
pub async fn persist<T, F>(
    step: &str,
    clock: &Clock,
    mut call: impl FnMut() -> F,
) -> Result<Option<T>, Refused>
where
    F: Future<Output = Result<T, Failure>>,
{
    let mut wait = FIRST_WAIT;
    loop {
        match call().await {
            Ok(value) => return Ok(Some(value)),
            Err(Failure::Refused) => return Err(Refused),
            Err(failure) if failure.lasting() => {
                eprintln!("PelBot: {step}: {failure}; not tried again");
                return Ok(None);
            }
            Err(failure) => {
                if failure == Failure::Limited {
                    wait = wait.max(LIMITED_WAIT);
                }
                eprintln!("PelBot: {step}: {failure}; again in {} s", wait.as_secs());
                clock.sleep(wait).await;
                wait = (wait * 2).min(LONGEST_WAIT);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::Failure;

    #[test]
    fn what_is_tried_again() {
        for lasting in [
            Failure::Refused,
            Failure::Unbuilt,
            Failure::Status(403),
            Failure::Status(404),
        ] {
            assert!(lasting.lasting(), "{lasting}");
        }
        for passing in [Failure::Limited, Failure::Status(503), Failure::Unread("x")] {
            assert!(!passing.lasting(), "{passing}");
        }
    }
}
