//! What a failed call to Discord was, in the bot's own words, and the calls of the start that
//! are tried again until Discord is reached. A library's error text, a body and an address are
//! never printed.

use std::fmt;
use std::future::Future;
use std::time::Duration;
use twilight_http::error::{Error, ErrorType};

const FIRST_WAIT: Duration = Duration::from_secs(5);
const LONGEST_WAIT: Duration = Duration::from_secs(300);

#[derive(Debug, PartialEq)]
pub enum Failure {
    /// Discord refused the bot's token.
    Refused,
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
            ErrorType::RequestError | ErrorType::RequestCanceled => Failure::Unread("not reached"),
            _ => Failure::Unbuilt,
        }
    }

    /// Whether trying the same call again can only end the same way.
    fn lasting(&self) -> bool {
        match self {
            Failure::Refused | Failure::Unbuilt => true,
            Failure::Status(status) => *status < 500 && *status != 429,
            Failure::Unread(_) => false,
        }
    }
}

impl fmt::Display for Failure {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Failure::Refused => f.write_str("status 401"),
            Failure::Status(status) => write!(f, "status {status}"),
            Failure::Unread(what) => f.write_str(what),
            Failure::Unbuilt => f.write_str("the request could not be made"),
        }
    }
}

/// Discord refused the bot's token: nothing the bot can do will change that.
#[derive(Debug, PartialEq)]
pub struct Refused;

/// Run a call of the start with growing waits until it is answered. A refused token is given
/// back as such; another lasting refusal is logged and gives `None`.
pub async fn persist<T, F>(step: &str, mut call: impl FnMut() -> F) -> Result<Option<T>, Refused>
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
                eprintln!("PelBot: {step}: {failure}; again in {} s", wait.as_secs());
                tokio::time::sleep(wait).await;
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
        for passing in [
            Failure::Status(429),
            Failure::Status(503),
            Failure::Unread("x"),
        ] {
            assert!(!passing.lasting(), "{passing}");
        }
    }
}
