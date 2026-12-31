//! What the bot is told by its environment and the token file. A value that is missing or
//! malformed ends the start with a line that names the variable and never its value.

use crate::secret::Token;
use hyper::Uri;
use std::fmt;
use std::path::PathBuf;
use twilight_model::id::marker::{ChannelMarker, GuildMarker};
use twilight_model::id::Id;

const DEFAULT_LIST_URL: &str = "https://master.multivoid.dev:10443/v1/lobbies";

const PICTURE_AT_MOST: usize = 1 << 20;

#[derive(Debug)]
pub struct Settings {
    pub token: Token,
    pub guilds: Vec<Id<GuildMarker>>,
    pub list_url: Uri,
    pub notice_room: Option<Id<ChannelMarker>>,
    /// A webhook whose messages are answered as a person's, for a demo server.
    pub trial_webhook: Option<u64>,
    /// Rooms and roles the bot says nothing to unasked.
    pub quiet_rooms: Vec<u64>,
    pub quiet_roles: Vec<u64>,
    /// Rooms where a message with no words is answered in Russian.
    pub ru_rooms: Vec<u64>,
    /// The FAQ's rooms, in any language, and the rooms where its questions are answered.
    pub faq_rooms: Vec<u64>,
    pub question_rooms: Vec<u64>,
    /// The pictures sent with the reply about AI, in turn.
    pub ai_pictures: Vec<Picture>,
    /// Where the time of the last start line is kept; the unit's `StateDirectory`.
    pub state_dir: Option<PathBuf>,
}

/// A picture file, read whole at the start.
#[derive(Clone, PartialEq)]
pub struct Picture {
    pub name: String,
    pub bytes: Vec<u8>,
}

impl fmt::Debug for Picture {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}, {} bytes", self.name, self.bytes.len())
    }
}

#[derive(Debug, PartialEq)]
pub struct Fault {
    pub name: &'static str,
    pub what: &'static str,
}

impl fmt::Display for Fault {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} {}", self.name, self.what)
    }
}

fn fault<T>(name: &'static str, what: &'static str) -> Result<T, Fault> {
    Err(Fault { name, what })
}

/// The settings from the variables `env` answers for. A variable set to nothing is not set.
pub fn load(env: impl Fn(&str) -> Option<String>) -> Result<Settings, Fault> {
    let set = |name: &str| env(name).filter(|v| !v.trim().is_empty());

    let token_file = match (set("BOT_TOKEN_FILE"), set("CREDENTIALS_DIRECTORY")) {
        (Some(path), _) => PathBuf::from(path),
        (None, Some(dir)) => PathBuf::from(dir).join("token"),
        (None, None) => return fault("BOT_TOKEN_FILE", "is not set"),
    };
    let Ok(text) = std::fs::read_to_string(token_file) else {
        return fault("BOT_TOKEN_FILE", "names a file that cannot be read");
    };
    let Some(token) = Token::parse(&text) else {
        return fault(
            "BOT_TOKEN_FILE",
            "names a file that is not one line of visible ASCII",
        );
    };

    let Some(list) = set("BOT_GUILDS") else {
        return fault("BOT_GUILDS", "is not set");
    };
    let mut guilds = Vec::new();
    for item in list.split(',').map(str::trim).filter(|i| !i.is_empty()) {
        match id(item) {
            Some(guild) => guilds.push(guild),
            None => return fault("BOT_GUILDS", "is not a comma list of server ids"),
        }
    }
    if guilds.is_empty() {
        return fault("BOT_GUILDS", "names no server");
    }

    let notice_room = match set("BOT_NOTICE_ROOM") {
        None => None,
        Some(text) => match id(text.trim()) {
            Some(room) => Some(room),
            None => return fault("BOT_NOTICE_ROOM", "is not a room id"),
        },
    };

    let trial_webhook = match ids(set, "BOT_TRIAL_WEBHOOK")?[..] {
        [] => None,
        [webhook] => Some(webhook),
        _ => return fault("BOT_TRIAL_WEBHOOK", "is not one webhook id"),
    };

    Ok(Settings {
        token,
        guilds,
        list_url: list_url(&env)?,
        notice_room,
        trial_webhook,
        quiet_rooms: ids(set, "BOT_QUIET_ROOMS")?,
        quiet_roles: ids(set, "BOT_QUIET_ROLES")?,
        ru_rooms: ids(set, "BOT_RU_ROOMS")?,
        faq_rooms: ids(set, "BOT_FAQ_ROOMS")?,
        question_rooms: ids(set, "BOT_QUESTION_ROOMS")?,
        ai_pictures: pictures(set("BOT_AI_PICTURES"))?,
        state_dir: set("STATE_DIRECTORY").map(PathBuf::from),
    })
}

/// The files at `paths`, parted by commas. Discord takes the kind of a file from its name.
fn pictures(paths: Option<String>) -> Result<Vec<Picture>, Fault> {
    let read = |path: &str| {
        let path = PathBuf::from(path.trim());
        let name = path.file_name()?.to_str()?.to_string();
        let bytes = std::fs::read(&path).ok()?;
        let fits = !bytes.is_empty() && bytes.len() <= PICTURE_AT_MOST;
        fits.then_some(Picture { name, bytes })
    };
    let read: Option<Vec<Picture>> = paths.iter().flat_map(|p| p.split(',')).map(read).collect();
    read.map_or_else(
        || {
            fault(
                "BOT_AI_PICTURES",
                "names a file that is not 1 byte to 1 MiB, or cannot be read",
            )
        },
        Ok,
    )
}

/// The list's address, https only.
pub fn list_url(env: impl Fn(&str) -> Option<String>) -> Result<Uri, Fault> {
    let text = env("BOT_LIST_URL")
        .filter(|v| !v.trim().is_empty())
        .unwrap_or_else(|| DEFAULT_LIST_URL.to_string());
    match text.trim().parse::<Uri>() {
        Ok(url) if url.scheme_str() == Some("https") && url.host().is_some() => Ok(url),
        _ => fault("BOT_LIST_URL", "is not an https address"),
    }
}

/// A comma list of ids; none when the variable is not set.
fn ids(set: impl Fn(&str) -> Option<String>, name: &'static str) -> Result<Vec<u64>, Fault> {
    let list = set(name).unwrap_or_default();
    let items = list.split(',').map(str::trim).filter(|i| !i.is_empty());
    let parsed = items.map(|i| i.parse::<u64>().ok().filter(|id| *id != 0));
    match parsed.collect() {
        Some(ids) => Ok(ids),
        None => fault(name, "is not a comma list of ids"),
    }
}

fn id<T>(text: &str) -> Option<Id<T>> {
    text.parse::<u64>().ok().and_then(Id::new_checked)
}

#[cfg(test)]
mod tests {
    use super::{list_url, load, Fault, DEFAULT_LIST_URL};
    use std::collections::HashMap;
    use std::path::PathBuf;

    const TOKEN: &str = "not-a-real.token_0123";

    fn token_file(name: &str, text: &str) -> PathBuf {
        let path = std::env::temp_dir().join(format!("coop-bot-{name}-{}", std::process::id()));
        std::fs::write(&path, text).unwrap();
        path
    }

    fn vars(pairs: &[(&str, &str)]) -> impl Fn(&str) -> Option<String> {
        let map: HashMap<String, String> = pairs
            .iter()
            .map(|(k, v)| (k.to_string(), v.to_string()))
            .collect();
        move |name| map.get(name).cloned()
    }

    #[test]
    fn a_whole_environment_loads_and_the_token_is_not_printed() {
        let path = token_file("whole", &format!("  {TOKEN}\n"));
        let path = path.to_str().unwrap();
        let settings = load(vars(&[
            ("BOT_TOKEN_FILE", path),
            ("BOT_GUILDS", "11, 12,"),
            ("BOT_NOTICE_ROOM", "13"),
            ("BOT_TRIAL_WEBHOOK", "14"),
            ("BOT_QUIET_ROOMS", "15,16"),
            ("BOT_QUIET_ROLES", "17"),
            ("BOT_RU_ROOMS", " 18 , 19,"),
            ("BOT_FAQ_ROOMS", "20,21"),
            ("BOT_QUESTION_ROOMS", "22"),
            ("STATE_DIRECTORY", "/var/lib/x"),
        ]))
        .unwrap();
        assert_eq!(settings.token.expose(), TOKEN);
        assert_eq!(
            settings.guilds.iter().map(|g| g.get()).collect::<Vec<_>>(),
            [11, 12]
        );
        assert_eq!(settings.notice_room.map(|r| r.get()), Some(13));
        assert_eq!(settings.trial_webhook, Some(14));
        assert_eq!(settings.quiet_rooms, [15, 16]);
        assert_eq!(settings.quiet_roles, [17]);
        assert_eq!(settings.ru_rooms, [18, 19]);
        assert_eq!(settings.faq_rooms, [20, 21]);
        assert_eq!(settings.question_rooms, [22]);
        assert_eq!(settings.list_url.to_string(), DEFAULT_LIST_URL);
        let printed = format!("{settings:?}");
        assert!(
            printed.contains("<token>") && !printed.contains(TOKEN),
            "{printed}"
        );
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn the_token_file_is_found_in_the_credentials_directory() {
        let dir = std::env::temp_dir().join(format!("coop-bot-cred-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("token"), TOKEN).unwrap();
        let settings = load(vars(&[
            ("CREDENTIALS_DIRECTORY", dir.to_str().unwrap()),
            ("BOT_GUILDS", "11"),
        ]))
        .unwrap();
        assert_eq!(settings.token.expose(), TOKEN);
        assert!(settings.notice_room.is_none() && settings.state_dir.is_none());
        assert!(settings.trial_webhook.is_none() && settings.ru_rooms.is_empty());
        assert!(settings.ai_pictures.is_empty());
        assert!(settings.faq_rooms.is_empty() && settings.question_rooms.is_empty());
        let _ = std::fs::remove_dir_all(dir);
    }

    #[test]
    fn each_missing_or_malformed_value_is_named_and_not_shown() {
        let good = token_file("good", TOKEN);
        let two_lines = token_file("two", &format!("{TOKEN}\nsecond-{TOKEN}\n"));
        let empty = token_file("empty", " \n");
        let good = good.to_str().unwrap();
        let cases: &[(&[(&str, &str)], &str)] = &[
            (&[("BOT_GUILDS", "11")], "BOT_TOKEN_FILE"),
            (
                &[("BOT_TOKEN_FILE", "/nowhere/at/all"), ("BOT_GUILDS", "11")],
                "BOT_TOKEN_FILE",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_AI_PICTURES", "/nowhere/at/all"),
                ],
                "BOT_AI_PICTURES",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", two_lines.to_str().unwrap()),
                    ("BOT_GUILDS", "11"),
                ],
                "BOT_TOKEN_FILE",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", empty.to_str().unwrap()),
                    ("BOT_GUILDS", "11"),
                ],
                "BOT_TOKEN_FILE",
            ),
            (&[("BOT_TOKEN_FILE", good)], "BOT_GUILDS"),
            (
                &[("BOT_TOKEN_FILE", good), ("BOT_GUILDS", "")],
                "BOT_GUILDS",
            ),
            (
                &[("BOT_TOKEN_FILE", good), ("BOT_GUILDS", ",")],
                "BOT_GUILDS",
            ),
            (
                &[("BOT_TOKEN_FILE", good), ("BOT_GUILDS", "11,abc")],
                "BOT_GUILDS",
            ),
            (
                &[("BOT_TOKEN_FILE", good), ("BOT_GUILDS", "0")],
                "BOT_GUILDS",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_NOTICE_ROOM", "x"),
                ],
                "BOT_NOTICE_ROOM",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_TRIAL_WEBHOOK", "14,15"),
                ],
                "BOT_TRIAL_WEBHOOK",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_QUIET_ROOMS", "#general"),
                ],
                "BOT_QUIET_ROOMS",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_QUIET_ROLES", "0"),
                ],
                "BOT_QUIET_ROLES",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_RU_ROOMS", "1;2"),
                ],
                "BOT_RU_ROOMS",
            ),
            (
                &[
                    ("BOT_TOKEN_FILE", good),
                    ("BOT_GUILDS", "11"),
                    ("BOT_LIST_URL", "http://a.b/"),
                ],
                "BOT_LIST_URL",
            ),
        ];
        for (pairs, name) in cases {
            let fault: Fault = load(vars(pairs)).unwrap_err();
            assert_eq!(fault.name, *name, "{pairs:?}");
            let said = format!("{fault} {fault:?}");
            assert!(!said.contains(TOKEN), "{said}");
        }
        for path in [good, two_lines.to_str().unwrap(), empty.to_str().unwrap()] {
            let _ = std::fs::remove_file(path);
        }
    }

    #[test]
    fn the_list_address_is_https_only() {
        assert_eq!(list_url(vars(&[])).unwrap().to_string(), DEFAULT_LIST_URL);
        assert!(list_url(vars(&[("BOT_LIST_URL", "https://example.test/v1/lobbies")])).is_ok());
        for bad in [
            "http://example.test/",
            "example.test",
            "/v1/lobbies",
            "ftp://a/",
            "https://",
        ] {
            assert!(list_url(vars(&[("BOT_LIST_URL", bad)])).is_err(), "{bad}");
        }
    }
}
