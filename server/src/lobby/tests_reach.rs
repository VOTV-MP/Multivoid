//! The reach checks through the `Reach` seam: what shows a row, when it is checked, what a result does
//! to it, and when it leaves. The clock is injected everywhere a time matters; no test touches a socket
//! here (the probe's own is in `reach_probe`).

use super::host::{h_host, HostCtx, NO_RELAYS};
use super::reach::{
    apply, mark_reached, release, run_job, summary, tick, unreached_deadline, CheckState, Job, Outcome, Reach, Stats,
    Target, K_FAILS, NEVER_STARTED_EXPIRY, REACHED_RECHECK, STARTED_EXPIRY, UNREACHED_GAP,
};
use super::{build_rows, h_heartbeat, h_visibility, listed_lobbies, Lobby, MasterState, MAX_LOBBIES_GLOBAL};
use crate::common::{captured, MAX_PROBES_IN_FLIGHT};
use crate::ice::HostTurn;
use serde_json::{json, Value};
use std::future::Future;
use std::net::{IpAddr, SocketAddr};
use std::pin::Pin;
use std::sync::atomic::Ordering;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

const PEER: &str = "203.0.113.7";

fn secs(n: u64) -> Duration {
    Duration::from_secs(n)
}

/// A clock far enough past the process start that nothing underflows.
fn clock() -> Instant {
    Instant::now() + secs(10_000_000)
}

/// A create body of a Direct host on `port`: `started` as given, or absent for an old build.
fn create_body(identity: &str, port: i64, started: Option<bool>) -> Value {
    let mut body = json!({"name": "t", "game": "0.9.0n", "proto": 216, "identity": identity, "conn": "direct",
                          "direct_port": port});
    if let Some(started) = started {
        body["started"] = json!(started);
    }
    body
}

fn identity(n: usize) -> String {
    format!("gen:{n:064x}")
}

/// A create as `peer` made it, naming `ip` (a header may say otherwise).
fn create_at(state: &mut MasterState, now: Instant, peer: &str, ip: &str, body: &Value) -> (u16, Value) {
    let mut ctx = HostCtx::test(now, &[], 0, &[]);
    ctx.peer = peer.parse().unwrap();
    h_host(state, &ctx, ip, body)
}

fn create(state: &mut MasterState, now: Instant, ip: &str, body: &Value) -> (u16, Value) {
    create_at(state, now, ip, ip, body)
}

fn beat_at(state: &mut MasterState, now: Instant, created: &Value, extra: Value) -> (u16, Value) {
    let mut body = json!({"sessionId": created["sessionId"], "token": created["token"]});
    body.as_object_mut().unwrap().extend(extra.as_object().unwrap().clone());
    h_heartbeat(state, &HostCtx::test(now, &[], 0, &[]), PEER, &body)
}

fn row<'a>(state: &'a MasterState, created: &Value) -> &'a Lobby {
    &state.lobbies[created["sessionId"].as_str().unwrap()]
}

fn shown(state: &MasterState) -> usize {
    listed_lobbies(state).count()
}

/// A scripted `Reach`: what each target answers, in order, then the last answer for good.
struct Script {
    answers: Mutex<Vec<Outcome>>,
    calls: Mutex<Vec<Target>>,
}

impl Script {
    fn new(answers: Vec<Outcome>) -> Arc<Script> {
        Arc::new(Script { answers: Mutex::new(answers), calls: Mutex::new(Vec::new()) })
    }
}

impl Reach for Script {
    fn probe(&self, target: Target) -> Pin<Box<dyn Future<Output = Outcome> + Send + '_>> {
        self.calls.lock().unwrap().push(target);
        let mut answers = self.answers.lock().unwrap();
        let next = if answers.len() > 1 { answers.remove(0) } else { answers[0] };
        Box::pin(async move { next })
    }
}

/// A created Direct host with the session started (a beat that says so), its row due for its first check.
fn started_row(state: &mut MasterState, now: Instant, ip: &str, n: usize) -> Value {
    let (status, created) = create(state, now, ip, &create_body(&identity(n), 7000 + n as i64, Some(false)));
    assert_eq!(status, 200, "{created}");
    beat_at(state, now, &created, json!({"started": true}));
    created
}

fn run_one(state: &mut MasterState, now: Instant, outcome: Outcome) -> Job {
    let mut jobs = tick(state, now);
    assert_eq!(jobs.len(), 1, "expected one due row");
    let job = jobs.remove(0);
    assert!(apply(state, &job, outcome, now));
    release(state, &job);
    job
}

#[test]
fn a_create_is_unreached_hidden_and_told_it_is_being_checked() {
    let (mut state, now) = (MasterState::new(), clock());
    let (status, created) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, Some(false)));
    assert_eq!((status, created["reach"].as_str()), (200, Some("checking")));
    assert_eq!(build_rows(&state).len(), 0, "an unchecked row was listed");
    assert_eq!(shown(&state), 0);
    // A join by id is not touched by REACH: it answers a listed row whatever its check says.
    let id = created["lobbyId"].as_str().unwrap();
    assert_eq!(super::h_join(&mut state, NO_RELAYS, "198.51.100.1", &json!({"lobbyId": id})).0, 200);
    // Nothing is due before the host says its session started.
    assert!(tick(&mut state, now + secs(1)).is_empty(), "a check was started before `started`");
}

#[test]
fn a_started_beat_makes_the_row_due_and_a_reached_row_is_shown() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    let (status, answer) = beat_at(&mut state, now, &created, json!({"started": true}));
    assert_eq!((status, answer["reach"].as_str()), (200, Some("checking")));
    let job = run_one(&mut state, now, Outcome::Reached);
    assert_eq!(job.target, Target::Direct("203.0.113.7:7001".parse().unwrap()));
    assert_eq!(shown(&state), 1, "a reached row was not shown");
    assert_eq!(build_rows(&state).len(), 1);
    assert_eq!(beat_at(&mut state, now, &created, json!({})).1["reach"], "reached");
    // The next check of a reached row is five minutes on.
    assert!(tick(&mut state, now + REACHED_RECHECK - secs(1)).is_empty());
    assert_eq!(tick(&mut state, now + REACHED_RECHECK).len(), 1);
}

#[test]
fn a_row_that_says_started_false_is_not_checked_until_it_says_true() {
    let (mut state, now) = (MasterState::new(), clock());
    let (_, created) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, Some(false)));
    beat_at(&mut state, now, &created, json!({"started": false}));
    assert!(tick(&mut state, now).is_empty());
    beat_at(&mut state, now, &created, json!({"started": true}));
    assert_eq!(tick(&mut state, now).len(), 1);
}

#[test]
fn a_legacy_host_is_counted_started_at_its_first_beat() {
    // An old build sends no `started` in its create or in any beat.
    let (mut state, now) = (MasterState::new(), clock());
    let (_, created) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, None));
    assert!(row(&state, &created).check.legacy);
    assert!(tick(&mut state, now).is_empty(), "a legacy row was checked before its first beat");
    beat_at(&mut state, now, &created, json!({"players_cur": 1}));
    run_one(&mut state, now, Outcome::Reached);
    assert_eq!(shown(&state), 1, "an old Direct host with an open port is not shown after its first beat");
}

#[test]
fn a_legacy_row_expires_ten_minutes_after_its_create_and_a_started_one_two_minutes_after_its_start() {
    let (mut state, now) = (MasterState::new(), clock());
    let (_, old) = create(&mut state, now, "198.51.100.1", &create_body(&identity(1), 7001, None));
    let (_, new) = create(&mut state, now, "198.51.100.2", &create_body(&identity(2), 7002, Some(false)));
    beat_at(&mut state, now + secs(40), &new, json!({"started": true}));
    let lo = |s: &MasterState, c: &Value| unreached_deadline(row(s, c)).unwrap();
    assert_eq!(lo(&state, &old), now + NEVER_STARTED_EXPIRY);
    assert_eq!(lo(&state, &new), now + secs(40) + STARTED_EXPIRY);
    // Beats extend neither.
    beat_at(&mut state, now + secs(80), &old, json!({}));
    beat_at(&mut state, now + secs(80), &new, json!({"started": true}));
    assert_eq!(lo(&state, &old), now + NEVER_STARTED_EXPIRY);
    assert_eq!(lo(&state, &new), now + secs(40) + STARTED_EXPIRY);
    // A new build that never says started takes the long clock too.
    let (_, idle) = create(&mut state, now, "198.51.100.3", &create_body(&identity(3), 7003, Some(false)));
    assert_eq!(lo(&state, &idle), now + NEVER_STARTED_EXPIRY);
    tick(&mut state, now + secs(40) + STARTED_EXPIRY - secs(1));
    assert!(state.lobbies.contains_key(new["sessionId"].as_str().unwrap()));
    let ((), lines) = captured::run(|| {
        tick(&mut state, now + secs(40) + STARTED_EXPIRY);
    });
    assert!(!state.lobbies.contains_key(new["sessionId"].as_str().unwrap()), "the started row outlived its window");
    assert!(state.lobbies.contains_key(old["sessionId"].as_str().unwrap()));
    assert!(lines.iter().any(|l| l.starts_with("expired ") && l.contains("never reached")), "{lines:?}");
    tick(&mut state, now + NEVER_STARTED_EXPIRY);
    assert!(state.lobbies.is_empty(), "the legacy and the never-started rows outlived ten minutes");
    assert!(state.lobby_by_public.is_empty());
}

#[test]
fn a_reached_row_does_not_expire_and_a_hidden_one_does_not_either() {
    let (mut state, now) = (MasterState::new(), clock());
    let reached = started_row(&mut state, now, "198.51.100.1", 1);
    run_one(&mut state, now, Outcome::Reached);
    let hidden = started_row(&mut state, now, "198.51.100.2", 2);
    state.lobbies.get_mut(hidden["sessionId"].as_str().unwrap()).unwrap().listed = false;
    tick(&mut state, now + NEVER_STARTED_EXPIRY + secs(1));
    assert!(state.lobbies.contains_key(reached["sessionId"].as_str().unwrap()));
    assert!(state.lobbies.contains_key(hidden["sessionId"].as_str().unwrap()), "a hidden row expired unreached");
}

#[test]
fn showing_a_hidden_row_gives_it_a_fresh_window() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    beat_at(&mut state, now, &created, json!({"listed": false}));
    // A hidden row is checked, not expired, however long it waits.
    tick(&mut state, now + secs(1000));
    assert!(state.lobbies.contains_key(created["sessionId"].as_str().unwrap()), "a hidden row expired");
    // Shown long after its start, its window opens at the show and not at the start.
    let shown_at = now + secs(1000);
    beat_at(&mut state, shown_at, &created, json!({"listed": true}));
    assert_eq!(unreached_deadline(row(&state, &created)), Some(shown_at + STARTED_EXPIRY));
    tick(&mut state, shown_at + STARTED_EXPIRY - secs(1));
    assert!(state.lobbies.contains_key(created["sessionId"].as_str().unwrap()), "a shown row lost its window");
    tick(&mut state, shown_at + STARTED_EXPIRY);
    assert!(state.lobbies.is_empty());
}

#[test]
fn k_failures_hide_a_reached_row_and_a_recovery_shows_it_again() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    run_one(&mut state, now, Outcome::Reached);
    // Failure 1 retries in 10 s, failure 2 in 30 s: the row stays shown meanwhile.
    let t1 = now + REACHED_RECHECK;
    run_one(&mut state, t1, Outcome::Failed);
    assert_eq!(shown(&state), 1);
    assert!(tick(&mut state, t1 + secs(9)).is_empty());
    let t2 = t1 + secs(10);
    run_one(&mut state, t2, Outcome::Failed);
    assert_eq!(shown(&state), 1, "two failures hid the row");
    assert!(tick(&mut state, t2 + secs(29)).is_empty());
    let t3 = t2 + secs(30);
    assert_eq!(K_FAILS, 3);
    run_one(&mut state, t3, Outcome::Failed);
    assert_eq!(shown(&state), 0, "{K_FAILS} failures did not hide the row");
    assert_eq!(beat_at(&mut state, t3, &created, json!({})).1["reach"], "unreachable");
    // The row is retried at the unreached gap and shown again by a success.
    let t4 = t3 + UNREACHED_GAP;
    run_one(&mut state, t4, Outcome::Reached);
    assert_eq!(shown(&state), 1, "a recovery did not show the row");
}

/// Every row due at `now` is probed and answered by `answer`; how many were.
fn answer_due(state: &mut MasterState, now: Instant, answer: impl Fn(&Job) -> Outcome) -> usize {
    let jobs = tick(state, now);
    for job in &jobs {
        assert!(apply(state, job, answer(job), now));
        release(state, job);
    }
    jobs.len()
}

/// `n` Direct rows, each in a bucket of its own, all reached at `now`.
fn reached_rows(state: &mut MasterState, now: Instant, n: usize) -> Vec<Value> {
    let rows: Vec<Value> = (0..n).map(|i| started_row(state, now, &format!("198.51.100.{}", i + 1), i)).collect();
    assert_eq!(answer_due(state, now, |_| Outcome::Reached), n);
    rows
}

#[test]
fn the_masters_own_network_down_spares_reached_rows_and_a_recovery_counts_again() {
    let (mut state, now) = (MasterState::new(), clock());
    reached_rows(&mut state, now, 6);
    let (_, lines) = captured::run(|| {
        // Six re-checks fail at once, then every ten seconds for two minutes: far past K_FAILS for each row.
        let mut at = now + REACHED_RECHECK;
        for _ in 0..13 {
            assert_eq!(answer_due(&mut state, at, |_| Outcome::Failed), 6);
            at += secs(10);
        }
        assert_eq!(shown(&state), 6, "the master's own network being down emptied the list");
        assert!(state.lobbies.values().all(|lo| lo.reached));
        // The network comes back: the checks count again, and one answer ends the exemption.
        assert_eq!(answer_due(&mut state, at, |_| Outcome::Reached), 6);
        assert!(state.lobbies.values().all(|lo| lo.check.fails == 0));
    });
    assert_eq!(lines.iter().filter(|l| l.contains("network looks down")).count(), 1, "{lines:?}");
    assert_eq!(lines.iter().filter(|l| l.contains("answered again")).count(), 1, "{lines:?}");
}

#[test]
fn a_lone_dead_reached_row_is_hidden_after_k_while_the_network_answers() {
    // One row fails three checks (10 s and 30 s apart): fewer than the five that read as a network down.
    let (mut state, now) = (MasterState::new(), clock());
    let rows = reached_rows(&mut state, now, 2);
    let dead = rows[0]["sessionId"].as_str().unwrap().to_string();
    let verdict = |job: &Job| if job.sid == dead { Outcome::Failed } else { Outcome::Reached };
    let mut at = now + REACHED_RECHECK;
    for wait in [0, 10, 30] {
        at += secs(wait);
        assert!(answer_due(&mut state, at, verdict) >= 1);
    }
    assert_eq!(K_FAILS, 3);
    assert_eq!(shown(&state), 1, "the dead row stayed, or the answering one went");
    assert!(!state.lobbies[&dead].reached);
}

#[test]
fn dead_reached_rows_are_cleared_while_a_check_has_been_answered_in_the_minute() {
    // Three dead rows make five failures inside the minute, but a neighbour answered in it: the network is up.
    let (mut state, now) = (MasterState::new(), clock());
    let rows = reached_rows(&mut state, now, 4);
    let healthy = rows[3]["sessionId"].as_str().unwrap().to_string();
    let verdict = |job: &Job| if job.sid == healthy { Outcome::Reached } else { Outcome::Failed };
    let mut at = now + REACHED_RECHECK;
    for wait in [0, 10, 30] {
        at += secs(wait);
        assert!(answer_due(&mut state, at, verdict) >= 3);
    }
    assert_eq!(shown(&state), 1, "dead rows were spared while the network answered");
    assert!(state.lobbies[&healthy].reached);
}

#[test]
fn junk_that_was_never_reached_cannot_make_the_network_look_down() {
    // Ten rows failing their first checks say nothing of the network: a dead reached row still clears.
    let (mut state, now) = (MasterState::new(), clock());
    let rows = reached_rows(&mut state, now, 1);
    let mut at = now + REACHED_RECHECK;
    for n in 0..10 {
        started_row(&mut state, at, &format!("203.0.113.{}", n + 1), 100 + n);
    }
    for wait in [0, 10, 30] {
        at += secs(wait);
        answer_due(&mut state, at, |_| Outcome::Failed);
    }
    assert!(!state.lobbies[rows[0]["sessionId"].as_str().unwrap()].reached, "junk spared a dead reached row");
}

#[test]
fn an_unreached_row_is_checked_every_ten_seconds_and_no_information_counts_nothing() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    run_one(&mut state, now, Outcome::Failed);
    assert_eq!(row(&state, &created).check.fails, 1);
    assert!(tick(&mut state, now + UNREACHED_GAP - Duration::from_millis(1)).is_empty());
    // A beat does not pull the next check closer than the gap.
    beat_at(&mut state, now + secs(5), &created, json!({"started": true}));
    assert!(tick(&mut state, now + secs(9)).is_empty(), "a beat shortened the gap");
    let t = now + UNREACHED_GAP;
    run_one(&mut state, t, Outcome::NoInfo);
    let lo = row(&state, &created);
    assert_eq!((lo.check.fails, lo.check.decided, lo.reached), (1, 1, false), "no information was counted");
    assert_eq!(beat_at(&mut state, t, &created, json!({})).1["reach"], "unreachable");
    // No information leaves a reached row reached.
    run_one(&mut state, t + UNREACHED_GAP, Outcome::Reached);
    run_one(&mut state, t + UNREACHED_GAP + REACHED_RECHECK, Outcome::NoInfo);
    assert!(row(&state, &created).reached);
}

#[test]
fn a_hidden_unreached_row_backs_off_ten_thirty_sixty_then_five_minutes() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    state.lobbies.get_mut(created["sessionId"].as_str().unwrap()).unwrap().listed = false;
    let mut at = now;
    for wait in [10, 30, 60, 300, 300] {
        run_one(&mut state, at, Outcome::Failed);
        assert!(tick(&mut state, at + secs(wait) - Duration::from_millis(1)).is_empty(), "retried before {wait} s");
        at += secs(wait);
    }
    // A hidden row is checked, never expired.
    assert!(state.lobbies.contains_key(created["sessionId"].as_str().unwrap()));
}

#[test]
fn a_hidden_unreached_row_that_cannot_be_probed_backs_off_the_same_way() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    state.lobbies.get_mut(created["sessionId"].as_str().unwrap()).unwrap().listed = false;
    let mut at = now;
    for wait in [10, 30, 60, 300, 300] {
        run_one(&mut state, at, Outcome::NoInfo);
        assert!(tick(&mut state, at + secs(wait) - Duration::from_millis(1)).is_empty(), "retried before {wait} s");
        at += secs(wait);
    }
    assert_eq!(row(&state, &created).check.decided, 0, "no information was counted");
}

#[test]
fn a_replaced_rows_probe_keeps_its_bucket_until_it_ends() {
    let (mut state, now) = (MasterState::new(), clock());
    started_row(&mut state, now, PEER, 1);
    let job = tick(&mut state, now).remove(0);
    // The same host creates again while the probe is out: a new row, due at its first started beat, same bucket.
    let (_, second) = create(&mut state, now, PEER, &create_body(&identity(1), 7001, Some(false)));
    beat_at(&mut state, now, &second, json!({"started": true}));
    assert!(!row(&state, &second).check.in_flight);
    assert!(tick(&mut state, now).is_empty(), "the replacement was probed beside its predecessor's probe");
    assert_eq!(summary(&state, 0, 0, 0)[0], "reach: 0 checked, 0 reached, 1 in flight");
    release(&mut state, &job);
    assert_eq!(tick(&mut state, now).len(), 1, "the bucket was not given back");
}

#[test]
fn a_row_with_no_target_is_told_the_word_for_its_kind_not_checking() {
    let (mut state, now) = (MasterState::new(), clock());
    // A private address a proxy header named: never probed, so never `checking`.
    let (_, via_proxy) =
        create_at(&mut state, now, "127.0.0.1", "10.0.0.9", &create_body(&identity(1), 7001, Some(true)));
    assert_eq!(via_proxy["reach"], "unreachable");
    assert_eq!(beat_at(&mut state, now, &via_proxy, json!({"started": true})).1["reach"], "unreachable");
    // An unproved Brokered row: no key anyone holds, so it is not registered anywhere.
    let unproved = p2p_row(&mut state, now, "198.51.100.2", 2, false);
    assert_eq!(beat_at(&mut state, now, &unproved, json!({})).1["reach"], "not_registered");
    // A row that can be probed and has not been is still being checked.
    let proved = p2p_row(&mut state, now, "198.51.100.3", 3, true);
    assert_eq!(beat_at(&mut state, now, &proved, json!({})).1["reach"], "checking");
}

#[test]
fn a_probe_result_for_a_replaced_row_is_dropped() {
    let (mut state, now) = (MasterState::new(), clock());
    let first = started_row(&mut state, now, PEER, 1);
    let mut jobs = tick(&mut state, now);
    let job = jobs.remove(0);
    // The same host creates again while the probe is out: a new row with a new generation.
    let (_, second) = create(&mut state, now, PEER, &create_body(&identity(1), 7001, Some(false)));
    assert_ne!(first["sessionId"], second["sessionId"]);
    assert!(!apply(&mut state, &job, Outcome::Reached, now), "a stale result was taken");
    assert!(!row(&state, &second).reached);
    // A row that is gone takes nothing either.
    state.lobbies.clear();
    assert!(!apply(&mut state, &job, Outcome::Reached, now));
}

#[test]
fn due_rows_go_longest_waiting_first_one_per_bucket_within_the_cap() {
    let (mut state, now) = (MasterState::new(), clock());
    // 100 buckets, each one row, due at staggered times; plus a second row in bucket 0 due earliest.
    let mut made = Vec::new();
    for n in 0..100usize {
        let ip = format!("198.51.{}.{}", n / 250, n % 250 + 1);
        let c = started_row(&mut state, now - secs(100) + Duration::from_millis(n as u64 * 10), &ip, n);
        made.push(c);
    }
    let twin = started_row(&mut state, now - secs(110), "198.51.0.1", 500);
    let jobs = tick(&mut state, now);
    assert_eq!(jobs.len(), MAX_PROBES_IN_FLIGHT, "the cap was not the limit");
    // The twin shares bucket 198.51.0.1 and was due first: it takes the bucket, the other row waits.
    let sids: Vec<&str> = jobs.iter().map(|j| j.sid.as_str()).collect();
    assert!(sids.contains(&twin["sessionId"].as_str().unwrap()));
    assert!(!sids.contains(&made[0]["sessionId"].as_str().unwrap()), "two probes for one bucket");
    // The 63 others are the longest-waiting ones: rows 1..=63 in order of their due time.
    for (i, c) in made.iter().enumerate().skip(1).take(MAX_PROBES_IN_FLIGHT - 1) {
        assert!(sids.contains(&c["sessionId"].as_str().unwrap()), "row {i} was passed over");
    }
    // Nothing more is handed out while all slots are held, and a held bucket takes no second probe.
    assert!(tick(&mut state, now).is_empty());
    let one = jobs.into_iter().find(|j| j.sid == twin["sessionId"].as_str().unwrap()).unwrap();
    assert!(apply(&mut state, &one, Outcome::Failed, now));
    release(&mut state, &one);
    // The freed slot and bucket go to the row that was passed over, and the twin itself waits its gap.
    let next = tick(&mut state, now);
    assert_eq!(next.len(), 1, "the freed slot was not taken, or taken twice");
    assert_eq!(next[0].sid, made[0]["sessionId"].as_str().unwrap());
    assert!(tick(&mut state, now).is_empty(), "a full table of probes took another");
}

#[test]
fn signed_junk_over_many_buckets_does_not_starve_an_honest_row() {
    // 1000 rows over 125 buckets plus one honest row: due rows are taken longest-waiting first, so the
    // honest row is reached within the rounds it needs, whatever the junk's tier.
    let (mut state, now) = (MasterState::new(), clock());
    for n in 0..MAX_LOBBIES_GLOBAL - 1 {
        let ip = format!("10.9.{}.{}", n % 125, n / 125 + 1);
        let mut lo = Lobby::new(&ip);
        lo.conn = "direct".into();
        lo.direct_port = 9000 + (n % 1000) as i64;
        lo.proved = true;
        lo.check.target = Some(Target::Direct(SocketAddr::new(IpAddr::from([203, 0, 113, (n % 250 + 1) as u8]), 9000)));
        lo.check.started = true;
        lo.created_at = now;
        lo.check.next_check = Some(now - secs(5)); // all junk has waited 5 s
        state.lobby_by_public.insert(lo.lobby_id.clone(), lo.session_id.clone());
        state.lobbies.insert(lo.session_id.clone(), lo);
    }
    let honest = started_row(&mut state, now - secs(30), "198.51.100.200", 7);
    assert!(row(&state, &honest).check.next_check.unwrap() < now - secs(5));
    let jobs = tick(&mut state, now);
    assert!(jobs.iter().any(|j| j.sid == honest["sessionId"].as_str().unwrap()), "the honest row waited behind junk");
}

#[test]
fn an_unproved_or_header_private_row_is_never_probed_and_the_minute_says_so() {
    let (mut state, now) = (MasterState::new(), clock());
    // The peer says 10.0.0.9 for itself through a loopback proxy: a header address in a private range.
    let (_, via_proxy) =
        create_at(&mut state, now, "127.0.0.1", "10.0.0.9", &create_body(&identity(1), 7001, Some(true)));
    beat_at(&mut state, now, &via_proxy, json!({"started": true}));
    assert!(row(&state, &via_proxy).check.target.is_none());
    // The peer itself on a LAN address (no proxy) is probed.
    let (_, lan) = create_at(&mut state, now, "10.0.0.10", "10.0.0.10", &create_body(&identity(2), 7002, Some(true)));
    beat_at(&mut state, now, &lan, json!({"started": true}));
    let jobs = tick(&mut state, now);
    assert_eq!(jobs.len(), 1);
    assert_eq!(jobs[0].target, Target::Direct("10.0.0.10:7002".parse().unwrap()));
    // A body `ip` field is read by nobody: the row's address is the request's.
    let mut body = create_body(&identity(3), 7003, Some(true));
    body["ip"] = json!("10.9.9.9");
    let (_, spoof) = create_at(&mut state, now, PEER, PEER, &body);
    assert_eq!(row(&state, &spoof).ip, PEER);
    let lines = summary(&state, 0, 0, 0);
    assert!(lines.iter().any(|l| l.contains("1 rows with a private address from a proxy header are not probed")), "{lines:?}");
    assert!(lines[0].starts_with("reach: 0 checked, 0 reached, 1 in flight"), "{lines:?}");
}

#[test]
fn the_summary_alerts_when_five_checks_reached_nobody() {
    let state = MasterState::new();
    assert_eq!(summary(&state, 4, 0, 0).len(), 1);
    assert!(summary(&state, 5, 0, 0).iter().any(|l| l == "reach: 5 checks, none reached"));
    assert_eq!(summary(&state, 5, 1, 0).len(), 1);
}

#[test]
fn a_spoofed_header_address_is_the_rows_address_only_as_a_header() {
    let (mut state, now) = (MasterState::new(), clock());
    // A peer that is not a trusted proxy cannot name another address: resolve_client_ip ignores the header.
    assert_eq!(super::resolve_client_ip("203.0.113.9", Some("10.0.0.1"), Some("10.0.0.1")), "203.0.113.9");
    // A trusted proxy's header is taken, and the row then says it came from a header.
    assert_eq!(super::resolve_client_ip("127.0.0.1", Some("198.51.100.4"), None), "198.51.100.4");
    let (_, created) =
        create_at(&mut state, now, "127.0.0.1", "198.51.100.4", &create_body(&identity(1), 7001, Some(true)));
    let lo = row(&state, &created);
    assert!(lo.ip_from_header);
    assert_eq!(lo.peer_ip, "127.0.0.1".parse::<IpAddr>().unwrap());
    // A public header address is probed (its owner's port, not the proxy's).
    beat_at(&mut state, now, &created, json!({"started": true}));
    assert_eq!(tick(&mut state, now)[0].target, Target::Direct("198.51.100.4:7001".parse().unwrap()));
    let (_, direct) = create(&mut state, now, "203.0.113.8", &create_body(&identity(2), 7002, Some(true)));
    assert!(!row(&state, &direct).ip_from_header);
}

#[test]
fn one_direct_row_per_address_and_port_the_newer_create_wins() {
    let (mut state, now) = (MasterState::new(), clock());
    let (_, first) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, Some(false)));
    // Another key at the same address and port replaces the row and starts unreached.
    mark_reached(&mut state, first["sessionId"].as_str().unwrap());
    let (status, second) = create(&mut state, now, PEER, &create_body(&identity(2), 7777, Some(false)));
    assert_eq!(status, 200);
    assert_eq!(state.lobbies.len(), 1, "two rows named one address and port");
    assert_ne!(first["lobbyId"], second["lobbyId"], "a different key inherited the old public id");
    assert!(!row(&state, &second).reached, "a different key inherited `reached`");
    assert!(!state.lobby_by_public.contains_key(first["lobbyId"].as_str().unwrap()));
    // Another port, or another address, is another row.
    create(&mut state, now, PEER, &create_body(&identity(3), 7778, Some(false)));
    create(&mut state, now, "203.0.113.8", &create_body(&identity(4), 7777, Some(false)));
    assert_eq!(state.lobbies.len(), 3);
    // The mapped form of an address is the same address.
    let (status, _) = create_at(&mut state, now, PEER, "::ffff:203.0.113.7", &create_body(&identity(5), 7777, Some(false)));
    assert_eq!(status, 200);
    assert_eq!(state.lobbies.len(), 3, "a mapped address was a different place");
}

#[test]
fn a_key_replace_at_the_same_place_keeps_reached_and_a_different_place_does_not() {
    let (mut state, now) = (MasterState::new(), clock());
    let (_, first) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, Some(false)));
    mark_reached(&mut state, first["sessionId"].as_str().unwrap());
    // The same key restarting at the same address and port keeps it, and is told so.
    let (_, again) = create(&mut state, now, PEER, &create_body(&identity(1), 7777, Some(false)));
    assert_eq!(again["reach"], "reached");
    assert!(row(&state, &again).reached);
    assert_eq!(shown(&state), 1);
    // It is still checked once its session starts.
    beat_at(&mut state, now, &again, json!({"started": true}));
    assert_eq!(tick(&mut state, now).len(), 1, "an inherited row was never checked again");
    // The same key at another port is a new place: unreached.
    let (_, moved) = create(&mut state, now, PEER, &create_body(&identity(1), 7780, Some(false)));
    assert!(!row(&state, &moved).reached);
    assert_eq!(moved["reach"], "checking");
}

#[test]
fn eviction_takes_the_unreached_before_the_reached_whatever_their_tier() {
    use crate::lobby::host::evict_if_full;
    let (mut state, now) = (MasterState::new(), clock());
    let mut proved_unreached = None;
    let mut unproved_reached = None;
    for i in 0..MAX_LOBBIES_GLOBAL {
        let mut lo = Lobby::new(&format!("10.{}.{}.1", i / 250, i % 250));
        lo.last_seen = now + Duration::from_millis(i as u64);
        lo.proved = i != 0;
        lo.reached = i != 1; // row 0: unproved, reached, the stalest; row 1: proved, unreached
        if i == 0 {
            unproved_reached = Some(lo.session_id.clone());
        }
        if i == 1 {
            proved_unreached = Some(lo.session_id.clone());
        }
        state.lobby_by_public.insert(lo.lobby_id.clone(), lo.session_id.clone());
        state.lobbies.insert(lo.session_id.clone(), lo);
    }
    evict_if_full(&mut state);
    assert!(!state.lobbies.contains_key(&proved_unreached.unwrap()), "an unreached row outlived a reached one");
    assert!(state.lobbies.contains_key(&unproved_reached.unwrap()), "a reached row was evicted first");
}

#[test]
fn a_visibility_toggle_does_not_change_reached_and_the_row_needs_both() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    run_one(&mut state, now, Outcome::Reached);
    let body = |listed| json!({"lobbyId": created["lobbyId"], "token": created["token"], "listed": listed});
    assert_eq!(h_visibility(&mut state, PEER, &body(false)).0, 200);
    assert_eq!((shown(&state), row(&state, &created).reached), (0, true));
    assert_eq!(h_visibility(&mut state, PEER, &body(true)).0, 200);
    assert_eq!(shown(&state), 1);
    // A hidden row is still checked.
    assert_eq!(h_visibility(&mut state, PEER, &body(false)).0, 200);
    assert_eq!(tick(&mut state, now + REACHED_RECHECK).len(), 1);
}

#[test]
fn a_beat_answers_the_reach_word_on_both_returns() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = started_row(&mut state, now, PEER, 1);
    // The plain answer.
    assert_eq!(beat_at(&mut state, now, &created, json!({})).1, json!({"ok": true, "reach": "checking"}));
    // The early return of a TURN answer: a host that holds another credential than the record's is sent
    // the record again, and the word rides that answer too.
    let sid = created["sessionId"].as_str().unwrap().to_string();
    let block = json!({"user": "u1", "ttl": 100});
    state.lobbies.get_mut(&sid).unwrap().turn = HostTurn::minted_now(&block, now);
    let (status, answer) = beat_at(&mut state, now, &created, json!({"turn_user": "another"}));
    assert_eq!(status, 200);
    assert!(answer.get("turn").is_some(), "the beat was not answered with the record: {answer}");
    assert_eq!(answer["reach"], "checking", "the TURN answer dropped the reach word");
}

#[tokio::test]
async fn a_probe_that_panics_or_hangs_is_no_information_and_releases_its_slot() {
    struct Bad(bool);
    impl Reach for Bad {
        fn probe(&self, _: Target) -> Pin<Box<dyn Future<Output = Outcome> + Send + '_>> {
            let hang = self.0;
            Box::pin(async move {
                if hang {
                    tokio::time::sleep(secs(3600)).await;
                }
                panic!("the probe panicked")
            })
        }
    }
    for hang in [false, true] {
        let shared: &'static Mutex<MasterState> = Box::leak(Box::new(Mutex::new(MasterState::new())));
        let now = Instant::now() + secs(10_000_000);
        let created = {
            let mut state = shared.lock().unwrap();
            started_row(&mut state, now, PEER, 1)
        };
        let job = tick(&mut shared.lock().unwrap(), now).remove(0);
        assert!(row(&shared.lock().unwrap(), &created).check.in_flight);
        let stats = Arc::new(Stats::default());
        // The hanging probe is cut at PROBE_TIMEOUT: this arm waits it out, once.
        run_job(shared, Arc::new(Bad(hang)), job, Arc::clone(&stats)).await;
        let state = shared.lock().unwrap();
        let lo = row(&state, &created);
        assert!(!lo.check.in_flight, "the slot was not released (hang={hang})");
        assert_eq!(state.probing.in_flight(), 0, "the bucket was not given back (hang={hang})");
        assert_eq!((lo.reached, lo.check.decided, lo.check.fails), (false, 0, 0), "counted something (hang={hang})");
        assert_eq!(stats.checked.load(Ordering::Relaxed), 0);
    }
}

#[tokio::test]
async fn a_scripted_probe_runs_through_the_job_and_reaches_the_row() {
    let shared: &'static Mutex<MasterState> = Box::leak(Box::new(Mutex::new(MasterState::new())));
    let now = Instant::now() + secs(10_000_000);
    let created = started_row(&mut shared.lock().unwrap(), now, PEER, 1);
    let script = Script::new(vec![Outcome::Reached]);
    let job = tick(&mut shared.lock().unwrap(), now).remove(0);
    let stats = Arc::new(Stats::default());
    run_job(shared, script.clone(), job, Arc::clone(&stats)).await;
    let state = shared.lock().unwrap();
    assert!(row(&state, &created).reached);
    assert_eq!(state.probing.in_flight(), 0);
    assert_eq!((stats.checked.load(Ordering::Relaxed), stats.reached.load(Ordering::Relaxed)), (1, 1));
    assert_eq!(script.calls.lock().unwrap().len(), 1);
}

/// A Brokered (P2P) row put in the table: `proved` or not, its session started, its first beat in.
fn p2p_row(state: &mut MasterState, now: Instant, ip: &str, n: usize, proved: bool) -> Value {
    let mut lo = Lobby::new(ip);
    lo.host_identity = identity(n);
    lo.proved = proved;
    lo.created_at = now;
    lo.generation = state.next_generation();
    lo.check = CheckState::at_create(&lo, &json!({"started": true}), now);
    let created = json!({"sessionId": lo.session_id, "token": lo.token, "lobbyId": lo.lobby_id});
    state.lobby_by_public.insert(lo.lobby_id.clone(), lo.session_id.clone());
    state.lobbies.insert(lo.session_id.clone(), lo);
    beat_at(state, now, &created, json!({"started": true}));
    created
}

#[test]
fn a_proved_brokered_row_is_checked_by_its_key_and_an_unproved_one_never() {
    let (mut state, now) = (MasterState::new(), clock());
    let proved = p2p_row(&mut state, now, "198.51.100.1", 1, true);
    let unproved = p2p_row(&mut state, now, "198.51.100.2", 2, false);
    let jobs = tick(&mut state, now);
    assert_eq!(jobs.len(), 1, "an unproved Brokered row was handed out");
    assert_eq!(jobs[0].target, Target::Brokered(identity(1)));
    assert_eq!(jobs[0].sid, proved["sessionId"].as_str().unwrap());
    assert!(row(&state, &unproved).check.target.is_none());
    // The unproved row is never shown, and leaves at its window like any unreached row.
    assert_eq!(shown(&state), 0);
    tick(&mut state, now + NEVER_STARTED_EXPIRY);
    assert!(!state.lobbies.contains_key(unproved["sessionId"].as_str().unwrap()), "an unproved Brokered row stayed");
}

#[test]
fn a_brokered_key_the_relay_does_not_hold_says_not_registered_and_one_it_holds_is_shown() {
    let (mut state, now) = (MasterState::new(), clock());
    let created = p2p_row(&mut state, now, "198.51.100.1", 1, true);
    run_one(&mut state, now, Outcome::Failed);
    assert_eq!(shown(&state), 0);
    assert_eq!(beat_at(&mut state, now, &created, json!({})).1["reach"], "not_registered");
    run_one(&mut state, now + UNREACHED_GAP, Outcome::Reached);
    assert_eq!(shown(&state), 1);
}

#[test]
fn a_silent_relay_passes_a_proved_row_on_its_proof_and_the_minute_says_so() {
    let (mut state, now) = (MasterState::new(), clock());
    p2p_row(&mut state, now, "198.51.100.1", 1, true);
    run_one(&mut state, now, Outcome::PassedOnProof);
    assert_eq!(shown(&state), 1, "a silent relay emptied the list of a proved Automatic lobby");
    let lines = summary(&state, 1, 1, 1);
    assert!(lines.iter().any(|l| l == "reach: signaling query unreachable, Brokered rows pass on proof"), "{lines:?}");
    assert!(!summary(&state, 1, 1, 0).iter().any(|l| l.contains("signaling")), "said it with no silent check");
    // Rechecked in five minutes like any reached row; a relay that then says no counts as a failure.
    assert_eq!(tick(&mut state, now + REACHED_RECHECK).len(), 1);
}

#[tokio::test]
async fn the_real_checker_asks_a_live_relay_and_a_dead_one() {
    use crate::lobby::reach::NetReach;
    use crate::signaling_query;
    use std::collections::HashSet;
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let query = listener.local_addr().unwrap();
    let held: HashSet<String> = [identity(1)].into_iter().collect();
    tokio::spawn(signaling_query::serve(listener, move |id| held.contains(id)));
    let net = NetReach { query };
    assert_eq!(net.probe(Target::Brokered(identity(1))).await, Outcome::Reached);
    assert_eq!(net.probe(Target::Brokered(identity(2))).await, Outcome::Failed);
    // A relay that is not there passes the row on its proof: no information, never a failure.
    let gone = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let dead = NetReach { query: gone.local_addr().unwrap() };
    drop(gone);
    assert_eq!(dead.probe(Target::Brokered(identity(1))).await, Outcome::PassedOnProof);
}
