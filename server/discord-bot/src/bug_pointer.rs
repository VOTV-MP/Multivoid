//! "Where bugs go": somebody taps a message about a bug, and a reply under it sends its author
//! to GitHub. Once for a message. Pure: it is told what was tapped and answers what to post or
//! why not; nothing of the message is kept but its id.

use crate::code_answer::Rooms;
use crate::code_finder::find;
use crate::code_table::CodeTable;
use crate::limits::Limits;
use crate::recent::Recent;
use crate::texts::{self, Lang, Pair};
use std::sync::{Arc, Mutex, PoisonError};
use std::time::{Duration, Instant};
use twilight_model::channel::message::Message;

const REMEMBERED: usize = 500;
const PER_PERSON: usize = 2;
const IN_ALL: usize = 60;
const PEOPLE: usize = 1000;

/// What the bot reads of the tapped message.
pub struct Tapped<'a> {
    pub room: u64,
    pub id: u64,
    /// Written by an application, a webhook or Discord itself.
    pub machine: bool,
    pub text: &'a str,
}

impl<'a> Tapped<'a> {
    pub fn of(message: &'a Message) -> Self {
        Tapped {
            room: message.channel_id.get(),
            id: message.id.get(),
            machine: message.author.bot
                || message.author.system == Some(true)
                || message.webhook_id.is_some(),
            text: &message.content,
        }
    }
}

/// The messages already answered, shared with whoever sends the reply: one that did not go out
/// is forgotten again.
#[derive(Clone)]
pub struct Answered(Arc<Mutex<Recent<u64>>>);

impl Answered {
    fn new() -> Self {
        // Kept until newer ones push them out.
        Answered(Arc::new(Mutex::new(Recent::new(Duration::MAX, REMEMBERED))))
    }

    pub fn forget(&self, message: u64) {
        let mut answered = self.0.lock().unwrap_or_else(PoisonError::into_inner);
        answered.forget(&message);
    }
}

pub struct BugPointer {
    quiet: Vec<u64>,
    russian: Vec<u64>,
    table: Arc<CodeTable>,
    answered: Answered,
    limits: Limits,
}

impl BugPointer {
    pub fn new(rooms: &Rooms, table: Arc<CodeTable>) -> Self {
        BugPointer {
            quiet: rooms.quiet.clone(),
            russian: rooms.russian.clone(),
            table,
            answered: Answered::new(),
            limits: Limits::new(PER_PERSON, IN_ALL, PEOPLE),
        }
    }

    pub fn answered(&self) -> Answered {
        self.answered.clone()
    }

    /// The text to post under the tapped message, in the language it is written in; or what to
    /// tell the person who tapped instead.
    pub fn on_tap(
        &mut self,
        person: u64,
        tapped: &Tapped,
        now: Instant,
    ) -> Result<&'static str, &'static Pair> {
        if tapped.machine || self.quiet.contains(&tapped.room) {
            return Err(&texts::NOT_HERE);
        }
        let mut answered = self
            .answered
            .0
            .lock()
            .unwrap_or_else(PoisonError::into_inner);
        if answered.holds(&tapped.id, now) {
            return Err(&texts::ALREADY);
        }
        if !self.limits.allow(person, now) {
            return Err(&texts::SLOW);
        }
        answered.note(tapped.id, now);
        let words = find(tapped.text, &self.table).rest;
        let lang = Lang::of_words(&words, self.russian.contains(&tapped.room));
        Ok(texts::BUGS.get(lang))
    }
}

#[cfg(test)]
mod tests {
    use super::{BugPointer, Tapped};
    use crate::code_answer::Rooms;
    use crate::code_table::CodeTable;
    use crate::texts;
    use std::sync::Arc;
    use std::time::{Duration, Instant};

    const ROOM: u64 = 20;
    const RUSSIAN: u64 = 21;
    const QUIET: u64 = 22;

    fn pointer() -> BugPointer {
        let rooms = Rooms {
            guilds: Vec::new(),
            trial_webhook: None,
            quiet: vec![QUIET],
            quiet_roles: Vec::new(),
            russian: vec![RUSSIAN],
        };
        BugPointer::new(&rooms, Arc::new(CodeTable::built_in().unwrap()))
    }

    fn tapped(id: u64, text: &str) -> Tapped<'_> {
        Tapped {
            room: ROOM,
            id,
            machine: false,
            text,
        }
    }

    /// What was said, as the pair's English half when it was a refusal.
    fn tap(
        pointer: &mut BugPointer,
        person: u64,
        tapped: &Tapped,
    ) -> Result<&'static str, &'static str> {
        pointer
            .on_tap(person, tapped, Instant::now())
            .map_err(|refusal| refusal.en)
    }

    #[test]
    fn the_reply_is_in_the_language_of_the_tapped_message() {
        let mut pointer = pointer();
        let russian = tapped(1, "\u{432}\u{44b}\u{43b}\u{435}\u{442}, MV-T01");
        assert_eq!(tap(&mut pointer, 1, &russian), Ok(texts::BUGS.ru));
        assert_eq!(
            tap(&mut pointer, 2, &tapped(2, "it crashed")),
            Ok(texts::BUGS.en)
        );
        let wordless = Tapped {
            room: RUSSIAN,
            ..tapped(3, "https://a.b/c")
        };
        assert_eq!(tap(&mut pointer, 3, &wordless), Ok(texts::BUGS.ru));
    }

    #[test]
    fn not_under_a_machines_message_nor_in_a_quiet_room() {
        let mut pointer = pointer();
        let by_bot = Tapped {
            machine: true,
            ..tapped(1, "x")
        };
        let quiet = Tapped {
            room: QUIET,
            ..tapped(2, "x")
        };
        for case in [by_bot, quiet] {
            assert_eq!(tap(&mut pointer, 1, &case), Err(texts::NOT_HERE.en));
        }
    }

    #[test]
    fn once_for_a_message_unless_the_reply_did_not_go_out() {
        let mut pointer = pointer();
        assert!(tap(&mut pointer, 1, &tapped(7, "x")).is_ok());
        assert_eq!(
            tap(&mut pointer, 2, &tapped(7, "x")),
            Err(texts::ALREADY.en)
        );
        pointer.answered().forget(7);
        assert!(tap(&mut pointer, 2, &tapped(7, "x")).is_ok());
    }

    #[test]
    fn two_a_minute_for_one_person() {
        let mut pointer = pointer();
        let start = Instant::now();
        let mut at = |id, seconds| {
            pointer
                .on_tap(5, &tapped(id, "x"), start + Duration::from_secs(seconds))
                .map_err(|refusal| refusal.en)
        };
        assert!(at(1, 0).is_ok() && at(2, 1).is_ok());
        assert_eq!(at(3, 2), Err(texts::SLOW.en));
        // The refused one was not noted as answered.
        assert!(at(3, 60).is_ok());
    }
}
