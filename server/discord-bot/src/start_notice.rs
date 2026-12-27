//! One line into the moderators' room when the bot starts, so that a start nobody made is seen.
//! A bot that restarts over and over says it at most once in ten minutes.

use crate::rest_error::{persist, Failure, Refused};
use std::path::Path;
use std::time::{SystemTime, UNIX_EPOCH};
use twilight_http::Client;
use twilight_model::id::marker::ChannelMarker;
use twilight_model::id::Id;

const APART: u64 = 600;
const LINE: &str = concat!("PelBot is up, ", env!("CARGO_PKG_VERSION"));
const LAST: &str = "last_notice";

/// Whether the line may be said at `now`, both in seconds since 1970. A time far ahead of the
/// clock is a clock that was set back, not a reason to stay silent.
fn due(last: Option<u64>, now: u64) -> bool {
    last.is_none_or(|last| now.abs_diff(last) >= APART)
}

pub async fn send(
    http: &Client,
    room: Id<ChannelMarker>,
    state_dir: Option<&Path>,
) -> Result<(), Refused> {
    let file = state_dir.map(|dir| dir.join(LAST));
    if file.is_none() {
        eprintln!("PelBot: STATE_DIRECTORY is not set, so the start line is not held back");
    }
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |d| d.as_secs());
    let last = file
        .as_ref()
        .and_then(|f| std::fs::read_to_string(f).ok())
        .and_then(|text| text.trim().parse().ok());
    if !due(last, now) {
        return Ok(());
    }
    let sent = persist("the start line", || async {
        let request = http.create_message(room).content(LINE);
        request.await.map_err(|e| Failure::of(&e))?;
        Ok(())
    })
    .await?;
    if let (Some(()), Some(file)) = (sent, file) {
        if std::fs::write(file, now.to_string()).is_err() {
            eprintln!("PelBot: the time of the start line could not be written");
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::{due, APART};

    #[test]
    fn once_in_ten_minutes() {
        let now = 1_000_000;
        assert!(due(None, now));
        assert!(!due(Some(now), now));
        assert!(!due(Some(now - APART + 1), now));
        assert!(due(Some(now - APART), now));
        assert!(!due(Some(now + 5), now), "a clock a little back");
        assert!(due(Some(now + APART), now), "a clock far back");
    }
}
