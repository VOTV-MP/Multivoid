//! The one reply to whoever asks whether the mod is made with AI, or calls it slop. Said once in a
//! room for a while: the bot states how the mod is made, with a picture, and does not argue.

use crate::ai_question::{asks, About};
use crate::code_answer::{Heard, Rooms};
use crate::limits::Limits;
use crate::recent::Recent;
use crate::settings::Picture;
use crate::texts::{Lang, AI, VIBECODED};
use std::sync::Arc;
use std::time::{Duration, Instant};

/// A room that was told is not told again for this long.
const AGAIN_AFTER: Duration = Duration::from_secs(3600);
const REMEMBERED: usize = 500;
const PER_PERSON: usize = 1;
const IN_ALL: usize = 5;
const PEOPLE: usize = 1000;

pub struct AiReply {
    pub text: &'static str,
    pub picture: Option<Arc<Picture>>,
}

pub struct AiAnswers {
    rooms: Arc<Rooms>,
    /// Sent in turn.
    pictures: Vec<Arc<Picture>>,
    next_picture: usize,
    told: Recent<u64>,
    limits: Limits,
}

impl AiAnswers {
    pub fn new(rooms: Arc<Rooms>, pictures: Vec<Picture>) -> Self {
        AiAnswers {
            rooms,
            pictures: pictures.into_iter().map(Arc::new).collect(),
            next_picture: 0,
            told: Recent::new(AGAIN_AFTER, REMEMBERED),
            limits: Limits::new(PER_PERSON, IN_ALL, PEOPLE),
        }
    }

    pub fn on_message(&mut self, heard: &Heard, now: Instant) -> Option<AiReply> {
        if !self.rooms.may_answer(heard) || self.told.holds(&heard.room, now) {
            return None;
        }
        let about = asks(heard.text)?;
        if !self.limits.allow(heard.author, now) {
            return None;
        }
        self.told.note(heard.room, now);
        let lang = Lang::of_words(heard.text, self.rooms.russian.contains(&heard.room));
        Some(match about {
            About::Vibecoded => AiReply {
                text: VIBECODED.get(lang),
                picture: None,
            },
            About::Made => AiReply {
                text: AI.get(lang),
                picture: self.take_picture(),
            },
        })
    }

    fn take_picture(&mut self) -> Option<Arc<Picture>> {
        let picture = self.pictures.get(self.next_picture)?.clone();
        self.next_picture = (self.next_picture + 1) % self.pictures.len();
        Some(picture)
    }
}

#[cfg(test)]
mod tests {
    use super::{AiAnswers, AGAIN_AFTER};
    use crate::code_answer::{Heard, Rooms};
    use crate::settings::Picture;
    use crate::texts::{AI, VIBECODED};
    use std::sync::Arc;
    use std::time::{Duration, Instant};

    const ASKED: &str = "is this mod made with AI?";

    fn answers() -> AiAnswers {
        let rooms = Rooms {
            guilds: vec![11],
            trial_webhook: None,
            quiet: vec![22],
            quiet_roles: vec![30],
            russian: vec![],
        };
        let picture = |name: &str| Picture {
            name: name.to_string(),
            bytes: vec![1],
        };
        AiAnswers::new(Arc::new(rooms), vec![picture("a.jpg"), picture("b.jpg")])
    }

    fn heard(room: u64, author: u64, text: &str) -> Heard<'_> {
        Heard {
            guild: Some(11),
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
    fn once_an_hour_in_a_room_and_in_the_askers_language() {
        let mut answers = answers();
        let start = Instant::now();
        let mut at =
            |heard: &Heard, after| answers.on_message(heard, start + after).map(|r| r.text);
        let zero = Duration::ZERO;
        assert_eq!(at(&heard(20, 1, ASKED), zero), Some(AI.en));
        let again = heard(20, 2, "over half of all commits");
        assert_eq!(at(&again, Duration::from_secs(60)), None);
        let russian = heard(21, 3, "мод написан ИИ?");
        assert_eq!(at(&russian, zero), Some(AI.ru));
        assert!(at(&heard(20, 2, ASKED), AGAIN_AFTER).is_some());
    }

    #[test]
    fn the_pictures_go_in_turn_and_vibecoded_gets_none() {
        let mut answers = answers();
        let now = Instant::now();
        let mut got = |room, text| {
            let reply = answers.on_message(&heard(room, room, text), now).unwrap();
            (reply.text, reply.picture.map(|p| p.name.clone()))
        };
        let named = |name: &str| Some(name.to_string());
        assert_eq!(got(1, ASKED), (AI.en, named("a.jpg")));
        assert_eq!(got(2, "is this vibecoded"), (VIBECODED.en, None));
        assert_eq!(got(3, "vibecoded slop"), (AI.en, named("b.jpg")));
        assert_eq!(got(4, "это вайбкод?"), (VIBECODED.ru, None));
        assert_eq!(got(5, ASKED), (AI.en, named("a.jpg")));
    }

    #[test]
    fn a_quiet_room_the_staff_and_other_talk_get_silence() {
        let mut answers = answers();
        let staff = Heard {
            roles: vec![30],
            ..heard(20, 1, ASKED)
        };
        for case in [heard(22, 1, ASKED), staff, heard(20, 1, "nice mod")] {
            assert!(answers.on_message(&case, Instant::now()).is_none());
        }
    }
}
