//! The time the bot's memories and limits count by. A test turns it forward; the program never
//! does.

use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

/// Copies share one time.
#[derive(Clone, Default)]
pub struct Clock {
    /// Seconds this clock is ahead of the machine's.
    ahead: Arc<AtomicU64>,
}

impl Clock {
    pub fn now(&self) -> Instant {
        Instant::now() + Duration::from_secs(self.ahead.load(Ordering::Relaxed))
    }

    pub fn turn(&self, seconds: u64) {
        self.ahead.fetch_add(seconds, Ordering::Relaxed);
    }
}

#[cfg(test)]
mod tests {
    use super::Clock;
    use std::time::Duration;

    #[test]
    fn turning_one_copy_turns_all() {
        let clock = Clock::default();
        let copy = clock.clone();
        let before = copy.now();
        clock.turn(3600);
        assert!(copy.now().duration_since(before) >= Duration::from_secs(3600));
    }
}
