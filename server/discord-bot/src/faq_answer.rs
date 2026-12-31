//! A question the FAQ answers, asked in a room for questions: the reply is a link to the answer and
//! its first line.

use crate::code_answer::{Heard, Rooms};
use crate::code_finder::own_words;
use crate::faq_page::Entry;
use crate::faq_question::{Questions, Topic};
use crate::faq_reader::Page;
use crate::limits::Limits;
use crate::recent::Recent;
use crate::texts::{Lang, IN_THE_FAQ};
use std::collections::BTreeMap;
use std::sync::Arc;
use std::time::{Duration, Instant};

/// A question answered in a room is not answered there again for this long.
const AGAIN_AFTER: Duration = Duration::from_secs(3600);
const REMEMBERED: usize = 2000;
/// Questions in one reply.
const AT_MOST: usize = 2;
const PER_PERSON: usize = 2;
const IN_ALL: usize = 20;
const PEOPLE: usize = 1000;

pub struct FaqAnswers {
    rooms: Arc<Rooms>,
    questions: Questions,
    /// Where questions are answered; nowhere else.
    asked_in: Vec<u64>,
    /// Each FAQ room, as last read. The older room, by its id, goes first.
    pages: BTreeMap<u64, Page>,
    answered: Recent<(u64, Topic)>,
    limits: Limits,
}

impl FaqAnswers {
    pub fn new(rooms: Arc<Rooms>, questions: Questions, asked_in: Vec<u64>) -> Self {
        FaqAnswers {
            rooms,
            questions,
            asked_in,
            pages: BTreeMap::new(),
            answered: Recent::new(AGAIN_AFTER, REMEMBERED),
            limits: Limits::new(PER_PERSON, IN_ALL, PEOPLE),
        }
    }

    /// What an FAQ room holds now.
    pub fn read(&mut self, page: Page) {
        self.pages.insert(page.room, page);
    }

    pub fn on_message(&mut self, heard: &Heard, now: Instant) -> Option<String> {
        // A reply is said to somebody, who will answer it.
        if heard.reply || !self.asked_in.contains(&heard.room) || !self.rooms.may_answer(heard) {
            return None;
        }
        let text: String = own_words(heard.text).into_iter().collect();
        let lang = Lang::of_words(&text, self.rooms.russian.contains(&heard.room));
        let answered = &self.answered;
        let entries: Vec<&Entry> = self
            .questions
            .asked_in(&text)
            .into_iter()
            .filter(|topic| !answered.holds(&(heard.room, *topic), now))
            .filter_map(|topic| {
                let here = self.pages.values().filter(|p| Some(p.guild) == heard.guild);
                here.flat_map(|p| &p.entries)
                    .find(|e| e.topic == topic && e.lang == lang)
            })
            .take(AT_MOST)
            .collect();
        if entries.is_empty() || !self.limits.allow(heard.author, now) {
            return None;
        }
        for entry in &entries {
            self.answered.note((heard.room, entry.topic), now);
        }
        let said = entries.iter().map(|entry| {
            let may_be = IN_THE_FAQ.get(lang);
            format!(
                "{may_be} [{}](<{}>)\n{}",
                entry.heading, entry.link, entry.first_line
            )
        });
        Some(said.collect::<Vec<_>>().join("\n"))
    }
}

#[cfg(test)]
mod tests {
    use super::{FaqAnswers, AGAIN_AFTER};
    use crate::code_answer::{Heard, Rooms};
    use crate::faq_page::entries;
    use crate::faq_question::Questions;
    use crate::faq_reader::Page;
    use std::sync::Arc;
    use std::time::{Duration, Instant};

    const HOME: u64 = 11;
    const ROOM: u64 = 20;
    const PAGE: &str = "### How do I change my skin?\nOpen Skins.\n### How do I change my name?\n\
                        In Profile.\n### Как сменить скин?\nОткройте «Скины».";
    const SKIN: &str = "This may be in the FAQ: [How do I change my skin?](<l>)\nOpen Skins.";
    const NAME: &str = "This may be in the FAQ: [How do I change my name?](<l>)\nIn Profile.";

    fn answers() -> FaqAnswers {
        let rooms = Rooms {
            guilds: vec![HOME, 12],
            trial_webhook: None,
            quiet: vec![22],
            quiet_roles: vec![30],
            russian: vec![],
        };
        let mut answers = FaqAnswers::new(
            Arc::new(rooms),
            Questions::built_in().unwrap(),
            vec![ROOM, 21, 22],
        );
        answers.read(Page {
            room: 25,
            guild: HOME,
            entries: entries(PAGE, "l"),
        });
        answers
    }

    fn heard(room: u64, author: u64, text: &str) -> Heard<'_> {
        Heard {
            guild: Some(HOME),
            room,
            author,
            machine: false,
            webhook: None,
            ordinary: true,
            reply: false,
            roles: Vec::new(),
            text,
        }
    }

    #[test]
    fn the_first_line_and_the_link_in_the_askers_language() {
        let mut answers = answers();
        let now = Instant::now();
        let mut said = |author, text| answers.on_message(&heard(ROOM, author, text), now);
        assert_eq!(said(1, "how do i change my skin").as_deref(), Some(SKIN));
        assert_eq!(
            said(2, "how do i change my name? and how do i change my skin?").as_deref(),
            Some(NAME),
            "the other was just answered"
        );
        assert_eq!(
            said(3, "а как скин поменять"),
            None,
            "nor in the other language"
        );
    }

    #[test]
    fn two_questions_in_one_message() {
        let both = "how do i change my name? and how do i change my skin?";
        let said = answers().on_message(&heard(ROOM, 1, both), Instant::now());
        assert_eq!(said, Some(format!("{NAME}\n{SKIN}")));
        let russian = answers().on_message(&heard(21, 1, "как скин поменять?"), Instant::now());
        let expected = "Возможно, это есть в FAQ: [Как сменить скин?](<l>)\nОткройте «Скины».";
        assert_eq!(russian.as_deref(), Some(expected));
    }

    #[test]
    fn once_an_hour_in_a_room() {
        let mut answers = answers();
        let start = Instant::now();
        let mut at = |room, author, after| {
            let heard = heard(room, author, "how do i change my skin");
            answers.on_message(&heard, start + after).is_some()
        };
        assert!(at(ROOM, 1, Duration::ZERO));
        assert!(!at(ROOM, 2, AGAIN_AFTER - Duration::from_secs(1)));
        assert!(at(21, 3, Duration::from_secs(5)), "another room");
        assert!(at(ROOM, 4, AGAIN_AFTER));
    }

    #[test]
    fn a_quote_and_a_link_are_not_the_persons_question() {
        for text in [
            "> how do i change my skin?\nits in the skins tab",
            ">>> how do i change my skin?",
            "https://example.test/how-do-i-change-my-skin?",
        ] {
            let said = answers().on_message(&heard(ROOM, 1, text), Instant::now());
            assert_eq!(said, None, "{text}");
        }
    }

    #[test]
    fn two_a_minute_to_one_person() {
        let mut answers = answers();
        let now = Instant::now();
        let mut said = |room, author, text| {
            answers
                .on_message(&heard(room, author, text), now)
                .is_some()
        };
        assert!(said(ROOM, 1, "how do i change my skin"));
        assert!(said(ROOM, 1, "how do i change my name"));
        assert!(!said(21, 1, "how do i change my skin"));
        assert!(
            said(21, 2, "how do i change my skin"),
            "still unanswered there"
        );
    }

    #[test]
    fn everywhere_else_silence() {
        let ask = |room| heard(room, 1, "how do i change my skin");
        let staff = Heard {
            roles: vec![30],
            ..ask(ROOM)
        };
        let reply = Heard {
            reply: true,
            ..ask(ROOM)
        };
        let no_faq = Heard {
            guild: Some(12),
            ..ask(ROOM)
        };
        let not_in_the_faq = heard(ROOM, 1, "how many players can play?");
        for case in [ask(23), ask(22), staff, reply, no_faq, not_in_the_faq] {
            assert!(answers().on_message(&case, Instant::now()).is_none());
        }
    }
}
