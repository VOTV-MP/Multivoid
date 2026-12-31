//! What was answered lately, so that it is not answered again: keys held for a while, no more
//! than a fixed number of them, the oldest going first.

use std::collections::VecDeque;
use std::time::{Duration, Instant};

pub struct Recent<K> {
    keep: Duration,
    most: usize,
    /// Oldest first.
    noted: VecDeque<(K, Instant)>,
}

impl<K: PartialEq> Recent<K> {
    pub fn new(keep: Duration, most: usize) -> Self {
        Recent {
            keep,
            most,
            noted: VecDeque::new(),
        }
    }

    pub fn holds(&self, key: &K, now: Instant) -> bool {
        self.noted
            .iter()
            .any(|(held, at)| held == key && now.saturating_duration_since(*at) < self.keep)
    }

    pub fn forget(&mut self, key: &K) {
        self.noted.retain(|(held, _)| held != key);
    }

    pub fn note(&mut self, key: K, now: Instant) {
        self.forget(&key);
        if self.noted.len() >= self.most {
            self.noted.pop_front();
        }
        self.noted.push_back((key, now));
    }
}

#[cfg(test)]
mod tests {
    use super::Recent;
    use std::time::{Duration, Instant};

    #[test]
    fn a_key_is_held_for_its_time() {
        let mut recent = Recent::new(Duration::from_secs(600), 10);
        let start = Instant::now();
        recent.note(1, start);
        assert!(recent.holds(&1, start + Duration::from_secs(599)));
        assert!(!recent.holds(&1, start + Duration::from_secs(600)));
        assert!(!recent.holds(&2, start));
    }

    #[test]
    fn past_the_bound_the_oldest_goes() {
        let mut recent = Recent::new(Duration::MAX, 2);
        let now = Instant::now();
        for key in [1, 2, 1, 3] {
            recent.note(key, now);
        }
        assert!(recent.holds(&1, now) && recent.holds(&3, now));
        assert!(!recent.holds(&2, now));
        assert_eq!(recent.noted.len(), 2);
    }
}
