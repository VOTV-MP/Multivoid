//! A code in somebody's message: whether the bot answers, and with what. Nobody asked it here,
//! so every doubt ends in silence. Pure: it is told what was written and when, and nothing of
//! the message is kept or printed.

use crate::code_finder::find;
use crate::code_table::{CodeTable, Row};
use crate::limits::Limits;
use crate::recent::Recent;
use crate::texts::Lang;
use std::sync::Arc;
use std::time::{Duration, Instant};
use twilight_model::channel::message::{Message, MessageType};

/// A code answered in a room is not answered there again for this long.
const AGAIN_AFTER: Duration = Duration::from_secs(600);
const REMEMBERED: usize = 2000;
/// Codes in one answer.
const AT_MOST: usize = 3;
const PER_PERSON: usize = 3;
const IN_ALL: usize = 30;
const PEOPLE: usize = 1000;

/// Where the bot speaks and whom it leaves alone, as its settings say.
pub struct Rooms {
    pub guilds: Vec<u64>,
    /// A webhook answered as if it were a person, for trying the bot out.
    pub trial_webhook: Option<u64>,
    pub quiet: Vec<u64>,
    pub quiet_roles: Vec<u64>,
    /// Where a message with no words in it is answered in Russian.
    pub russian: Vec<u64>,
}

impl Rooms {
    /// Whether a message may be answered at all: a person's own words, in a server and a room
    /// where the bot speaks.
    pub fn may_answer(&self, heard: &Heard) -> bool {
        let trial = heard.webhook.is_some() && heard.webhook == self.trial_webhook;
        let person = trial || (!heard.machine && heard.webhook.is_none());
        heard
            .guild
            .is_some_and(|guild| self.guilds.contains(&guild))
            && person
            && heard.ordinary
            && !self.quiet.contains(&heard.room)
            && !heard.roles.iter().any(|r| self.quiet_roles.contains(r))
    }
}

/// What the bot reads of a message.
pub struct Heard<'a> {
    pub guild: Option<u64>,
    pub room: u64,
    pub author: u64,
    /// An application or Discord's own system account.
    pub machine: bool,
    pub webhook: Option<u64>,
    /// Written by someone: a plain message or a reply, not a notice of Discord's.
    pub ordinary: bool,
    /// Said to somebody, as Discord's reply.
    pub reply: bool,
    pub roles: Vec<u64>,
    pub text: &'a str,
}

impl<'a> Heard<'a> {
    pub fn of(message: &'a Message) -> Self {
        Heard {
            guild: message.guild_id.map(|id| id.get()),
            room: message.channel_id.get(),
            author: message.author.id.get(),
            machine: message.author.bot || message.author.system == Some(true),
            webhook: message.webhook_id.map(|id| id.get()),
            ordinary: matches!(message.kind, MessageType::Regular | MessageType::Reply),
            reply: message.kind == MessageType::Reply,
            roles: message
                .member
                .iter()
                .flat_map(|member| member.roles.iter().map(|role| role.get()))
                .collect(),
            text: &message.content,
        }
    }
}

/// The text of the reply to send.
#[derive(Debug, PartialEq)]
pub struct Reply(pub String);

/// The codes' lines, as every answer about codes words them.
pub fn lines(rows: &[&Row], lang: Lang) -> String {
    rows.iter()
        .take(AT_MOST)
        .map(|row| format!("`{}` {}", row.code, row.text.get(lang)))
        .collect::<Vec<_>>()
        .join("\n")
}

pub struct CodeAnswers {
    rooms: Arc<Rooms>,
    table: Arc<CodeTable>,
    /// The codes answered lately, each with its room.
    answered: Recent<(u64, &'static str)>,
    limits: Limits,
}

impl CodeAnswers {
    pub fn new(rooms: Arc<Rooms>, table: Arc<CodeTable>) -> Self {
        CodeAnswers {
            rooms,
            table,
            answered: Recent::new(AGAIN_AFTER, REMEMBERED),
            limits: Limits::new(PER_PERSON, IN_ALL, PEOPLE),
        }
    }

    pub fn on_message(&mut self, heard: &Heard, now: Instant) -> Option<Reply> {
        let rooms = &self.rooms;
        if !rooms.may_answer(heard) {
            return None;
        }
        let found = find(heard.text, &self.table);
        let fresh: Vec<&Row> = found
            .codes
            .into_iter()
            .filter(|row| !self.answered.holds(&(heard.room, row.code), now))
            .take(AT_MOST)
            .collect();
        // Only an answer that is given counts against anybody.
        if fresh.is_empty() || !self.limits.allow(heard.author, now) {
            return None;
        }
        // Noted before the reply is sent: one that then fails keeps its ten minutes all the same, so
        // that a room the bot cannot write in is not tried again at every mention.
        for row in &fresh {
            self.answered.note((heard.room, row.code), now);
        }
        let lang = Lang::of_words(&found.rest, rooms.russian.contains(&heard.room));
        Some(Reply(lines(&fresh, lang)))
    }
}

#[cfg(test)]
mod tests {
    use super::{CodeAnswers, Heard, Rooms, AGAIN_AFTER};
    use crate::code_table::CodeTable;
    use std::sync::Arc;
    use std::time::{Duration, Instant};
    use twilight_model::channel::message::Message;
    use twilight_model::util::Timestamp;

    const HOME: u64 = 11;
    const ROOM: u64 = 20;
    const RUSSIAN: u64 = 21;
    const QUIET: u64 = 22;
    const STAFF: u64 = 30;
    const TRIAL: u64 = 40;

    fn answers() -> CodeAnswers {
        let rooms = Rooms {
            guilds: vec![HOME],
            trial_webhook: Some(TRIAL),
            quiet: vec![QUIET],
            quiet_roles: vec![STAFF],
            russian: vec![RUSSIAN],
        };
        CodeAnswers::new(Arc::new(rooms), Arc::new(CodeTable::built_in().unwrap()))
    }

    fn heard(text: &str) -> Heard<'_> {
        Heard {
            guild: Some(HOME),
            room: ROOM,
            author: 5,
            machine: false,
            webhook: None,
            ordinary: true,
            reply: false,
            roles: Vec::new(),
            text,
        }
    }

    fn said(answers: &mut CodeAnswers, heard: &Heard) -> Option<String> {
        answers.on_message(heard, Instant::now()).map(|r| r.0)
    }

    fn is_russian(text: &str) -> bool {
        text.chars().any(|c| ('\u{400}'..='\u{4ff}').contains(&c))
    }

    #[test]
    fn a_persons_known_code_is_answered_with_its_line() {
        let table = CodeTable::built_in().unwrap();
        let row = table.get("MV-T01").unwrap();
        assert_eq!(
            said(&mut answers(), &heard("got mv t01 again")),
            Some(format!("`MV-T01` {}", row.text.en))
        );
    }

    #[test]
    fn who_and_where_get_silence() {
        let cases = [
            Heard {
                guild: None,
                ..heard("MV-T01")
            },
            Heard {
                guild: Some(12),
                ..heard("MV-T01")
            },
            Heard {
                machine: true,
                ..heard("MV-T01")
            },
            Heard {
                webhook: Some(41),
                ..heard("MV-T01")
            },
            Heard {
                ordinary: false,
                ..heard("MV-T01")
            },
            Heard {
                room: QUIET,
                ..heard("MV-T01")
            },
            Heard {
                roles: vec![1, STAFF],
                ..heard("MV-T01")
            },
            heard("MV-T99"),
            heard("no code here"),
        ];
        let mut answers = answers();
        for (at, case) in cases.iter().enumerate() {
            assert_eq!(said(&mut answers, case), None, "case {at}");
        }
        assert!(
            said(&mut answers, &heard("MV-T01")).is_some(),
            "nothing was counted"
        );
        let trial = Heard {
            machine: true,
            webhook: Some(TRIAL),
            room: RUSSIAN,
            ..heard("MV-T01")
        };
        assert!(said(&mut answers, &trial).is_some());
    }

    #[test]
    fn once_in_ten_minutes_in_one_room_and_three_at_most() {
        let mut answers = answers();
        let start = Instant::now();
        let mut at =
            |heard: &Heard, after: Duration| answers.on_message(heard, start + after).map(|r| r.0);
        let four = heard("MV-T01 MV-J08 MV-J20 MV-H18");
        let first = at(&four, Duration::ZERO).unwrap();
        assert_eq!(first.lines().count(), 3);
        assert!(!first.contains("MV-H18"));
        let second = at(&four, Duration::from_secs(1)).unwrap();
        assert_eq!(second.lines().count(), 1, "only the one left out: {second}");
        assert!(second.starts_with("`MV-H18`"));
        assert_eq!(at(&four, Duration::from_secs(2)), None);
        let elsewhere = Heard {
            room: 23,
            author: 6,
            ..heard("MV-T01")
        };
        assert!(at(&elsewhere, Duration::from_secs(3)).is_some());
        assert!(at(&heard("MV-T01"), AGAIN_AFTER).is_some());
    }

    #[test]
    fn three_a_minute_for_one_and_thirty_in_all() {
        let mut answers = answers();
        let now = Instant::now();
        let mut answered = |author, room| {
            let heard = Heard {
                author,
                room,
                ..heard("MV-T01")
            };
            answers.on_message(&heard, now).is_some()
        };
        for room in 100..103 {
            assert!(answered(1, room));
        }
        assert!(!answered(1, 103));
        for person in 200..227 {
            assert!(answered(person, person));
        }
        assert!(!answered(999, 999));
    }

    #[test]
    fn the_words_give_the_language_and_without_words_the_room() {
        let cases = [
            ("MV-T01", ROOM, false),
            ("MV-T01", RUSSIAN, true),
            ("MV-J08 ???", RUSSIAN, true),
            (
                "\u{43d}\u{435} \u{437}\u{430}\u{448}\u{451}\u{43b}, MV-T05",
                ROOM,
                true,
            ),
            ("help with MV-H18", RUSSIAN, false),
            ("\u{41c}V-\u{422}02", ROOM, false),
        ];
        let mut answers = answers();
        for (author, (text, room, russian)) in cases.into_iter().enumerate() {
            let heard = Heard {
                room,
                author: author as u64,
                ..heard(text)
            };
            let reply = said(&mut answers, &heard).unwrap();
            assert_eq!(is_russian(&reply), russian, "{text}");
        }
    }

    // The shape Discord sends, with invented ids.
    #[test]
    fn what_is_read_of_a_message() {
        let json = r#"{"id":"1","channel_id":"20","guild_id":"11","type":19,"content":"MV-T01",
            "author":{"id":"5","username":"u","discriminator":"0","avatar":null},
            "member":{"roles":["30"],"joined_at":null,"deaf":false,"mute":false,"flags":0},
            "attachments":[],"embeds":[],"mentions":[],"mention_roles":[],
            "mention_everyone":false,"pinned":false,"tts":false,
            "timestamp":"SENT","edited_timestamp":null}"#;
        let epoch = Timestamp::from_secs(0).unwrap().iso_8601().to_string();
        let json = json.replace("SENT", &epoch);
        let message: Message = serde_json::from_str(&json).unwrap();
        let heard = Heard::of(&message);
        assert_eq!((heard.guild, heard.room, heard.author), (Some(11), 20, 5));
        assert_eq!(
            (heard.machine, heard.webhook, heard.ordinary),
            (false, None, true)
        );
        assert_eq!((heard.roles.as_slice(), heard.text), (&[30][..], "MV-T01"));
    }
}
