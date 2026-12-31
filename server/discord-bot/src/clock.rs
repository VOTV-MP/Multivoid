//! The time the bot's memories, limits and waits count by. A test turns it forward; the program
//! never does.

use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::Notify;

/// Copies share one time.
#[derive(Clone, Default)]
pub struct Clock {
    /// Seconds this clock is ahead of the machine's.
    ahead: Arc<AtomicU64>,
    turned: Arc<Notify>,
}

impl Clock {
    pub fn now(&self) -> Instant {
        Instant::now() + Duration::from_secs(self.ahead.load(Ordering::Relaxed))
    }

    pub fn turn(&self, seconds: u64) {
        self.ahead.fetch_add(seconds, Ordering::Relaxed);
        self.turned.notify_waiters();
    }

    /// Waits until this clock has gone `long` further, by itself or by being turned.
    pub async fn sleep(&self, long: Duration) {
        let until = self.now() + long;
        loop {
            let turned = self.turned.notified();
            tokio::pin!(turned);
            // Listening before the time is read, so that no turn falls between the two.
            turned.as_mut().enable();
            let left = until.saturating_duration_since(self.now());
            if left.is_zero() {
                return;
            }
            tokio::select! {
                () = tokio::time::sleep(left) => {}
                () = turned => {}
            }
        }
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

    #[tokio::test(flavor = "current_thread")]
    async fn a_wait_ends_when_the_clock_is_turned_far_enough() {
        let clock = Clock::default();
        let waiting = clock.sleep(Duration::from_secs(60));
        tokio::pin!(waiting);
        let turns = async {
            clock.turn(55);
            tokio::task::yield_now().await;
            clock.turn(5);
        };
        tokio::select! {
            biased;
            () = &mut waiting => panic!("ended before its time"),
            () = turns => {}
        }
        waiting.await;
    }
}
