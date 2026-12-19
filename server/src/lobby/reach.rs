//! Whether the master has reached a lobby's host: the state a row carries, when it is checked, what a
//! result does to it, when an unreached row expires, and the checker task that runs the probes.
//!
//! A row is shown when it is `listed` (the host's own switch) AND `reached` (this module's). Handlers stay
//! synchronous and only set fields; the checker takes the due rows under the lock, probes with NO lock held
//! (each probe in its own task, under a timeout) and applies each result under the lock only if the row still
//! exists with the generation it was taken at. A result is a fact about a moment: a row replaced since is
//! not the row that was probed.
//!
//! MTA's comment drops a server after three queries with no reply (`uiCacheNoReplyCount`,
//! Client/core/ServerBrowser/CServerList.cpp:577); its code tests `> 3` (CServerCache.cpp:297,503). K_FAILS is
//! three, spaced here by `reached_retry` (10 s, 30 s) where MTA's counts are a user refresh apart. What counts
//! nothing is NO INFORMATION: no socket for the family, no route, and a failure while `Egress` says the
//! master's own network is down.

use super::reach_probe::{self, Refusal};
use super::reach_signal;
use super::{drop_lobby, Lobby, MasterState};
use crate::common::{ip_bucket, log, MAX_PROBES_IN_FLIGHT};
use serde_json::Value;
use std::collections::{HashSet, VecDeque};
use std::future::Future;
use std::net::{IpAddr, SocketAddr};
use std::pin::Pin;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::{Duration, Instant};

/// A reached row is checked again this often.
pub const REACHED_RECHECK: Duration = Duration::from_secs(300);
/// The least gap between two checks of an unreached row.
pub const UNREACHED_GAP: Duration = Duration::from_secs(10);
/// Failed checks in a row that clear `reached`.
pub const K_FAILS: u32 = 3;
/// An unreached row expires this long after its first `started` beat.
pub const STARTED_EXPIRY: Duration = Duration::from_secs(120);
/// An unreached row that never said `started` (an old build) expires this long after its create.
pub const NEVER_STARTED_EXPIRY: Duration = Duration::from_secs(600);
/// The whole of one probe, whatever it does.
pub const PROBE_TIMEOUT: Duration = Duration::from_secs(5);
const TICK: Duration = Duration::from_secs(1);
const SUMMARY: Duration = Duration::from_secs(60);
/// The window `Egress` judges over, and how many failed re-checks of reached rows it takes to read it as down.
const EGRESS_WINDOW: Duration = Duration::from_secs(60);
const EGRESS_FAILS: usize = 5;

/// Whether the master's own UDP is down, read from the Direct checks it has made. Five failed re-checks of
/// REACHED rows inside a minute, with no Direct check answered in that minute, is a network that is gone, not
/// five hosts that are: such a failure counts nothing and the row keeps its state. MTA does the same: it
/// removes no server while its own link to the master list is down (CServerList.cpp:367-377,
/// `RemoveNonResponding`). Junk rows are never reached, so they cannot trip it; a lone dead reached row
/// makes three checks, so it still clears after `K_FAILS`.
#[derive(Default)]
pub struct Egress {
    last_ok: Option<Instant>,
    /// The newest `EGRESS_FAILS` failed re-checks of reached rows.
    fails: VecDeque<Instant>,
    down: bool,
}

impl Egress {
    /// A Direct check was answered: the network is up.
    fn answered(&mut self, now: Instant) {
        self.last_ok = Some(now);
        if std::mem::take(&mut self.down) {
            log("reach: a Direct check was answered again, failed checks count again");
        }
    }

    /// A reached row's Direct re-check failed. True when the master's network looks down, so it counts nothing.
    fn failed(&mut self, now: Instant) -> bool {
        self.fails.push_back(now);
        while self.fails.len() > EGRESS_FAILS {
            self.fails.pop_front();
        }
        let within = |t: Instant| now.saturating_duration_since(t) <= EGRESS_WINDOW;
        let down = self.fails.len() == EGRESS_FAILS
            && self.fails.front().is_some_and(|t| within(*t))
            && !self.last_ok.is_some_and(within);
        if down && !self.down {
            log(&format!(
                "reach: {EGRESS_FAILS} failed re-checks in a minute and none answered: the master's own \
                 network looks down, failed Direct checks count nothing"
            ));
        }
        self.down = down;
        down
    }
}

/// The probes in flight, counted by the guard of each (`Slot`), not by the rows: a row replaced or dropped
/// while its probe runs still holds its address bucket until the probe ends.
#[derive(Default)]
pub struct Probing {
    /// The address buckets with a probe in flight: one probe per bucket, so this is also the count.
    busy: HashSet<String>,
    egress: Egress,
}

impl Probing {
    /// Probes in flight.
    pub fn in_flight(&self) -> usize {
        self.busy.len()
    }
}

/// What a probe is aimed at.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Target {
    /// A Direct host's own address.
    Direct(SocketAddr),
    /// A Brokered host's key (`gen:<64 hex>`), asked of the signaling relay. Proved rows only.
    Brokered(String),
}

/// What one probe found out.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    /// The host answered.
    Reached,
    /// The relay did not answer, so a proved Brokered row passes on its proof (`reach_signal`): counted as
    /// reached, and named in the minute's line.
    PassedOnProof,
    /// The host's address stayed silent: a failure, counted.
    Failed,
    /// The probe could not be made (no socket for the family, no route, a probe task that died): the
    /// row's state is kept and nothing is counted.
    NoInfo,
}

/// The seam: one implementation dispatching on the target kind, and a scripted one in the tests.
pub trait Reach: Send + Sync {
    fn probe(&self, target: Target) -> Pin<Box<dyn Future<Output = Outcome> + Send + '_>>;
}

/// The real checks: the GNS challenge to a Direct host's own address, and the relay's answer for a
/// Brokered host's key. `query` is the relay's query port.
pub struct NetReach {
    pub query: SocketAddr,
}

impl Reach for NetReach {
    fn probe(&self, target: Target) -> Pin<Box<dyn Future<Output = Outcome> + Send + '_>> {
        Box::pin(async move {
            match target {
                Target::Direct(addr) => reach_probe::probe_direct(addr).await,
                Target::Brokered(identity) => reach_signal::probe_brokered(self.query, &identity).await,
            }
        })
    }
}

/// What a row carries for its checks.
pub struct CheckState {
    /// What to probe; None when the row cannot be probed (see `skipped`, or a kind with no check).
    pub target: Option<Target>,
    pub skipped: Option<Refusal>,
    /// The host said its session started (or, for `legacy`, has beaten once).
    pub started: bool,
    /// The create and every beat so far carried no `started` field: an old build, counted started at its
    /// first beat and held to the never-started expiry.
    pub legacy: bool,
    pub started_at: Option<Instant>,
    /// When the row's unreached window last opened: it became listed, or it lost `reached`. A row that stops
    /// answering is given the same window to recover that a new one has, not the remainder of its first.
    pub window_from: Instant,
    /// Checks that decided (reached or failed).
    pub decided: u32,
    /// Failed checks in a row.
    pub fails: u32,
    /// Checks in a row that could not be made (no information), for a hidden row's backoff.
    pub no_info: u32,
    pub last_check: Option<Instant>,
    pub next_check: Option<Instant>,
    pub in_flight: bool,
}

impl CheckState {
    /// A row with nothing checked and nothing due.
    pub fn new(now: Instant) -> CheckState {
        CheckState {
            target: None,
            skipped: None,
            started: false,
            legacy: false,
            started_at: None,
            window_from: now,
            decided: 0,
            fails: 0,
            no_info: 0,
            last_check: None,
            next_check: None,
            in_flight: false,
        }
    }

    /// The state of a row at its create: its target (from the row's own address and how it was learned),
    /// and whether the host speaks `started`. Nothing is due: the row waits for its first started beat.
    pub fn at_create(lo: &Lobby, body: &Value, now: Instant) -> CheckState {
        let mut check = CheckState::new(now);
        if lo.conn == "direct" {
            match reach_probe::direct_target(&lo.ip, lo.direct_port, lo.ip_from_header, lo.peer_ip) {
                Ok(addr) => check.target = Some(Target::Direct(addr)),
                Err(why) => check.skipped = Some(why),
            }
        } else if lo.proved {
            // An unproved identity names a key nobody has shown they hold: such a row is never checked, so
            // never shown, and the relay's word about its key would say nothing about its host.
            check.target = Some(Target::Brokered(lo.host_identity.clone()));
        }
        match started_field(body) {
            Some(started) => {
                check.started = started;
                check.started_at = started.then_some(now);
            }
            None => check.legacy = true,
        }
        check
    }
}

/// The `started` a body carries: only a JSON bool counts, and an absent field is None (an old build).
fn started_field(body: &Value) -> Option<bool> {
    match body.get("started") {
        Some(Value::Bool(b)) => Some(*b),
        Some(_) => Some(false),
        None => None,
    }
}

/// Whether `ip` is not the address the TCP peer itself had: it was taken from a proxy header.
pub fn from_header(ip: &str, peer: IpAddr) -> bool {
    reach_probe::parse_ip(ip) != Some(reach_probe::normalize(peer))
}

/// Whether two rows list the same place: the same kind of row at the same address and port.
pub fn same_endpoint(a: &Lobby, b: &Lobby) -> bool {
    let same_ip = match (reach_probe::parse_ip(&a.ip), reach_probe::parse_ip(&b.ip)) {
        (Some(x), Some(y)) => x == y,
        _ => a.ip == b.ip, // an address that does not parse is compared as written
    };
    a.conn == b.conn && a.direct_port == b.direct_port && same_ip
}

/// What the host is told (`reach` in the create and beat answers): `reached` while the last verdict is that
/// it can be reached; for a row that has no target, so no check will ever decide (a Direct address the master
/// will not probe, an unproved Brokered key), the word for its kind at once; else `checking` until a check
/// has decided, then the word for the kind of row.
pub fn word(lo: &Lobby) -> &'static str {
    let direct = lo.conn == "direct";
    if lo.reached {
        "reached"
    } else if lo.check.target.is_none() || lo.check.decided > 0 {
        if direct {
            "unreachable"
        } else {
            "not_registered"
        }
    } else {
        "checking"
    }
}

/// The row just became listed: an unreached row's window starts now.
pub fn shown(lo: &mut Lobby, now: Instant) {
    lo.check.window_from = now;
}

/// A beat's part of the checks: take `started`, and make an unreached started row due.
pub fn on_beat(lo: &mut Lobby, body: &Value, was_listed: bool, now: Instant) {
    match started_field(body) {
        Some(started) => {
            lo.check.legacy = false;
            lo.check.started = started;
        }
        None if lo.check.legacy => lo.check.started = true,
        None => {}
    }
    if lo.check.started && lo.check.started_at.is_none() {
        lo.check.started_at = Some(now);
    }
    if lo.listed && !was_listed {
        shown(lo, now);
    }
    schedule(lo, now);
}

/// Make an unreached (or never decided) started row due: at once, but not within a gap of its last check.
/// A hidden row's backoff is not shortened by a beat; showing it (a listed beat) is what shortens it.
fn schedule(lo: &mut Lobby, now: Instant) {
    let listed = lo.listed;
    let reached = lo.reached;
    let c = &mut lo.check;
    if !c.started || c.target.is_none() || c.in_flight || (reached && c.decided > 0) {
        return;
    }
    let candidate = c.last_check.map_or(now, |t| (t + UNREACHED_GAP).max(now));
    c.next_check = Some(match c.next_check {
        None => candidate,
        Some(due) if listed => due.min(candidate),
        Some(due) => due,
    });
}

/// When an unreached row expires, None for a row that cannot: reached, or hidden (not seen anyway, and a
/// hidden row is how a code reaches a game).
pub fn unreached_deadline(lo: &Lobby) -> Option<Instant> {
    if lo.reached || !lo.listed {
        return None;
    }
    let base = match (lo.check.started && !lo.check.legacy, lo.check.started_at) {
        (true, Some(at)) => at + STARTED_EXPIRY,
        _ => lo.created_at + NEVER_STARTED_EXPIRY,
    };
    Some(base.max(lo.check.window_from + STARTED_EXPIRY))
}

/// A hidden unreached row's wait after its `fails`-th failure: 10, 30 and 60 s, then 5 min.
fn hidden_backoff(fails: u32) -> Duration {
    Duration::from_secs(match fails {
        0 | 1 => 10,
        2 => 30,
        3 => 60,
        _ => 300,
    })
}

/// A reached row's wait after its `fails`-th failure in a row.
fn reached_retry(fails: u32) -> Duration {
    Duration::from_secs(match fails {
        0 | 1 => 10,
        _ => 30,
    })
}

fn after_unreached(lo: &Lobby, now: Instant) -> Instant {
    now + if lo.listed { UNREACHED_GAP } else { hidden_backoff(lo.check.fails) }
}

/// One probe handed out: the row, the generation it was taken at, what to probe, and the address bucket it
/// holds until its `Slot` is dropped.
#[derive(Clone, Debug)]
pub struct Job {
    pub sid: String,
    pub generation: u64,
    pub target: Target,
    pub bucket: String,
}

/// Rows due now, longest-waiting first, at most one per address bucket and none for a bucket that has a
/// probe in flight, within the master-wide cap. The longest wait first is the whole fairness rule: an
/// order that favoured signed rows let signed junk starve an honest one.
fn take_due(state: &mut MasterState, now: Instant) -> Vec<Job> {
    let mut due: Vec<(Instant, String)> = state
        .lobbies
        .values()
        .filter(|lo| !lo.check.in_flight && lo.check.target.is_some())
        .filter_map(|lo| lo.check.next_check.filter(|t| *t <= now).map(|t| (t, lo.session_id.clone())))
        .collect();
    due.sort();
    let mut jobs = Vec::new();
    for (_, sid) in due {
        if state.probing.in_flight() >= MAX_PROBES_IN_FLIGHT {
            break;
        }
        let Some(lo) = state.lobbies.get_mut(&sid) else { continue };
        let Some(target) = lo.check.target.clone() else { continue };
        let bucket = ip_bucket(&lo.ip);
        if !state.probing.busy.insert(bucket.clone()) {
            continue;
        }
        lo.check.in_flight = true;
        jobs.push(Job { sid, generation: lo.generation, target, bucket });
    }
    jobs
}

/// A finished probe gives its address bucket back. Run by its `Slot` when the task ends by any road.
pub fn release(state: &mut MasterState, job: &Job) {
    state.probing.busy.remove(&job.bucket);
}

/// Drop the unreached rows whose window has passed.
fn expire_unreached(state: &mut MasterState, now: Instant) {
    let dead: Vec<(String, String)> = state
        .lobbies
        .values()
        .filter(|lo| unreached_deadline(lo).is_some_and(|at| now >= at))
        .map(|lo| (lo.session_id.clone(), lo.lobby_id.clone()))
        .collect();
    for (sid, pub_id) in dead {
        drop_lobby(state, &sid, &pub_id);
        log(&format!("expired {pub_id} (never reached)"));
    }
}

/// One checker tick: the unreached rows past their window leave, and the rows now due are handed out.
pub fn tick(state: &mut MasterState, now: Instant) -> Vec<Job> {
    expire_unreached(state, now);
    take_due(state, now)
}

/// Take a probe's outcome into its row, only if the row still exists with the generation it was taken at.
/// Returns whether it was taken.
pub fn apply(state: &mut MasterState, job: &Job, outcome: Outcome, now: Instant) -> bool {
    let Some(lo) = state.lobbies.get_mut(&job.sid).filter(|lo| lo.generation == job.generation) else {
        return false;
    };
    lo.check.in_flight = false;
    lo.check.last_check = Some(now);
    let direct = matches!(job.target, Target::Direct(_));
    match outcome {
        Outcome::NoInfo => {
            // A hidden unreached row backs off as after a failure; a listed or reached one keeps the gap.
            lo.check.no_info += 1;
            let wait = if lo.listed || lo.reached { UNREACHED_GAP } else { hidden_backoff(lo.check.no_info) };
            lo.check.next_check = Some(now + wait);
        }
        Outcome::Reached | Outcome::PassedOnProof => {
            if direct {
                state.probing.egress.answered(now);
            }
            if !lo.reached {
                log(&format!("reach {} reached", lo.lobby_id));
            }
            lo.reached = true;
            lo.check.decided += 1;
            lo.check.fails = 0;
            lo.check.no_info = 0;
            lo.check.next_check = Some(now + REACHED_RECHECK);
        }
        Outcome::Failed if direct && lo.reached && state.probing.egress.failed(now) => {
            // No information: the master's own network is down. The row stays as it was.
            lo.check.next_check = Some(now + UNREACHED_GAP);
        }
        Outcome::Failed => {
            lo.check.decided += 1;
            lo.check.fails += 1;
            lo.check.no_info = 0;
            if lo.reached && lo.check.fails < K_FAILS {
                lo.check.next_check = Some(now + reached_retry(lo.check.fails));
            } else {
                if lo.reached {
                    log(&format!("reach {} lost after {K_FAILS} failed checks", lo.lobby_id));
                    lo.reached = false;
                    lo.check.fails = 0;
                    lo.check.window_from = now;
                }
                lo.check.next_check = Some(after_unreached(lo, now));
            }
        }
    }
    true
}

/// Poison-tolerant lock, as `lock_state`.
fn lock(shared: Shared) -> MutexGuard<'static, MasterState> {
    shared.lock().unwrap_or_else(|e| e.into_inner())
}

/// The state the checker works on: the master's one, or a leaked one in a test.
pub type Shared = &'static Mutex<MasterState>;

/// A row's in-flight slot, released when the task ends by any road, a panic included.
struct Slot {
    shared: Shared,
    job: Job,
}

impl Drop for Slot {
    fn drop(&mut self) {
        let mut state = lock(self.shared);
        release(&mut state, &self.job);
        if let Some(lo) = state.lobbies.get_mut(&self.job.sid).filter(|lo| lo.generation == self.job.generation) {
            lo.check.in_flight = false;
        }
    }
}

/// What the checker counted since its last summary line.
#[derive(Default)]
pub struct Stats {
    pub checked: AtomicU64,
    pub reached: AtomicU64,
    /// Brokered checks the relay did not answer, passed on proof (counted in both of the above).
    pub passed: AtomicU64,
}

/// Run one probe in its own task under the timeout and apply what it found. A probe that panics or runs
/// out its time is NO INFORMATION: the row's state is kept and its slot is released.
pub async fn run_job(shared: Shared, reach: Arc<dyn Reach>, job: Job, stats: Arc<Stats>) {
    let _slot = Slot { shared, job: job.clone() };
    let target = job.target.clone();
    let mut probe = tokio::spawn(async move { reach.probe(target).await });
    let outcome = match tokio::time::timeout(PROBE_TIMEOUT, &mut probe).await {
        Ok(Ok(outcome)) => outcome,
        Ok(Err(why)) => {
            log(&format!("reach: a probe task ended without an answer: {why}"));
            Outcome::NoInfo
        }
        Err(_) => {
            probe.abort();
            Outcome::NoInfo
        }
    };
    if outcome != Outcome::NoInfo {
        stats.checked.fetch_add(1, Ordering::Relaxed);
        if matches!(outcome, Outcome::Reached | Outcome::PassedOnProof) {
            stats.reached.fetch_add(1, Ordering::Relaxed);
        }
        if outcome == Outcome::PassedOnProof {
            stats.passed.fetch_add(1, Ordering::Relaxed);
        }
    }
    apply(&mut lock(shared), &job, outcome, Instant::now());
}

/// The minute's lines: what was checked, what is in flight, and the situations a human must be told.
pub fn summary(state: &MasterState, checked: u64, reached: u64, passed: u64) -> Vec<String> {
    let in_flight = state.probing.in_flight();
    let mut lines = vec![format!("reach: {checked} checked, {reached} reached, {in_flight} in flight")];
    // Five decided checks and not one reached is an encoding that drifted or a network that is down.
    if checked >= 5 && reached == 0 {
        lines.push(format!("reach: {checked} checks, none reached"));
    }
    if passed > 0 {
        lines.push("reach: signaling query unreachable, Brokered rows pass on proof".to_string());
    }
    let private = state.lobbies.values().filter(|lo| lo.check.skipped == Some(Refusal::PrivateFromHeader)).count();
    if private > 0 {
        lines.push(format!("reach: {private} rows with a private address from a proxy header are not probed"));
    }
    lines
}

/// The checker: a tick a second, each due row probed in a task of its own. It never returns; the master
/// exits if it does.
pub async fn checker(shared: Shared, reach: Arc<dyn Reach>) {
    let stats = Arc::new(Stats::default());
    let mut next_summary = Instant::now() + SUMMARY;
    loop {
        tokio::time::sleep(TICK).await;
        let now = Instant::now();
        let jobs = tick(&mut lock(shared), now);
        for job in jobs {
            tokio::spawn(run_job(shared, Arc::clone(&reach), job, Arc::clone(&stats)));
        }
        if now >= next_summary {
            next_summary = now + SUMMARY;
            let lines = summary(
                &lock(shared),
                stats.checked.swap(0, Ordering::Relaxed),
                stats.reached.swap(0, Ordering::Relaxed),
                stats.passed.swap(0, Ordering::Relaxed),
            );
            for line in lines {
                log(&line);
            }
        }
    }
}

/// A test's way to make a row visible without a check.
#[cfg(test)]
pub fn mark_reached(state: &mut MasterState, sid: &str) {
    if let Some(lo) = state.lobbies.get_mut(sid) {
        lo.reached = true;
        lo.check.decided += 1;
    }
}

/// Every row of the table, made visible.
#[cfg(test)]
pub fn mark_all_reached(state: &mut MasterState) {
    let sids: Vec<String> = state.lobbies.keys().cloned().collect();
    for sid in sids {
        mark_reached(state, &sid);
    }
}
