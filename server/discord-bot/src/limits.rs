//! How many commands are let through: a few a minute for one person and more in all. A refused
//! command costs nothing, and nobody is remembered for longer than the window.

use std::collections::{HashMap, VecDeque};
use std::time::{Duration, Instant};

const WINDOW: Duration = Duration::from_secs(60);
const PER_PERSON: usize = 5;
const IN_ALL: usize = 60;
const PEOPLE: usize = 1000;

pub struct Limits {
    per_person: usize,
    in_all: usize,
    people_max: usize,
    /// When each command of the last window was let through, oldest first.
    all: VecDeque<Instant>,
    people: HashMap<u64, VecDeque<Instant>>,
}

impl Default for Limits {
    fn default() -> Self {
        Self::new(PER_PERSON, IN_ALL, PEOPLE)
    }
}

impl Limits {
    pub fn new(per_person: usize, in_all: usize, people_max: usize) -> Self {
        Limits {
            per_person,
            in_all,
            people_max,
            all: VecDeque::new(),
            people: HashMap::new(),
        }
    }

    /// Whether an answer to this person at `now` would be let through. Nothing is counted.
    pub fn room_for(&mut self, person: u64, now: Instant) -> bool {
        self.forget(now);
        let theirs = self.people.get(&person).map_or(0, VecDeque::len);
        theirs < self.per_person && self.all.len() < self.in_all
    }

    /// Whether an answer to this person at `now` is let through; counted only if it is.
    pub fn allow(&mut self, person: u64, now: Instant) -> bool {
        if !self.room_for(person, now) {
            return false;
        }
        let theirs = self.people.get(&person).map_or(0, VecDeque::len);
        if theirs == 0 && self.people.len() >= self.people_max {
            let oldest = self
                .people
                .iter()
                .min_by_key(|(_, t)| t.back())
                .map(|(id, _)| *id);
            if let Some(oldest) = oldest {
                self.people.remove(&oldest);
            }
        }
        self.people.entry(person).or_default().push_back(now);
        self.all.push_back(now);
        true
    }

    fn forget(&mut self, now: Instant) {
        fn prune(times: &mut VecDeque<Instant>, now: Instant) {
            while times
                .front()
                .is_some_and(|t| now.saturating_duration_since(*t) >= WINDOW)
            {
                times.pop_front();
            }
        }
        prune(&mut self.all, now);
        self.people.retain(|_, times| {
            prune(times, now);
            !times.is_empty()
        });
    }
}

#[cfg(test)]
mod tests {
    use super::{Limits, IN_ALL, PER_PERSON, WINDOW};
    use std::time::{Duration, Instant};

    #[test]
    fn five_a_minute_for_one_person() {
        let mut limits = Limits::default();
        let start = Instant::now();
        let at = |s| start + Duration::from_secs(s);
        for s in 0..PER_PERSON as u64 {
            assert!(limits.allow(1, at(s)));
        }
        assert!(!limits.allow(1, at(30)));
        assert!(
            limits.allow(2, at(30)),
            "another person has their own count"
        );
        // The first command leaves the window; the refused one took no place in it.
        assert!(limits.allow(1, at(60)));
        assert!(!limits.allow(1, at(60)));
    }

    #[test]
    fn sixty_a_minute_in_all_and_a_refusal_costs_nothing() {
        let mut limits = Limits::default();
        let start = Instant::now();
        for person in 0..IN_ALL as u64 {
            assert!(limits.allow(person, start));
        }
        for person in 100..200 {
            assert!(!limits.allow(person, start));
        }
        assert_eq!(
            limits.people.len(),
            IN_ALL,
            "a refused person is not remembered"
        );
        assert!(limits.allow(100, start + WINDOW));
        assert_eq!(
            limits.people.len(),
            1,
            "everybody else is forgotten after a minute"
        );
    }

    #[test]
    fn the_table_is_bounded_and_the_oldest_goes() {
        let mut limits = Limits::new(PER_PERSON, 10_000, 3);
        let start = Instant::now();
        for person in 1..=4u64 {
            assert!(limits.allow(person, start + Duration::from_millis(person)));
        }
        assert_eq!(limits.people.len(), 3);
        assert!(!limits.people.contains_key(&1));
    }
}
