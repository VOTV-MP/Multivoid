//! Join codes through the handlers: what a create is told, what no list says, what a join by code answers and
//! when it refuses, how a code survives a replace, a restart and a renewal, and that no log line carries one.
//! The code's own functions (alphabet, normaliser, tag) are tested in `join_code`.

use super::host::{evict_if_full, h_challenge, h_host, HostCtx, NO_RELAYS, TEST_CODE_SECRET};
use super::join_code::{h_code_renew, miss_line, route_join, tag, tag_ok, ALPHABET, RL_JOIN_CODE};
use super::reach::{apply, mark_all_reached, release, tick, Outcome, NEVER_STARTED_EXPIRY};
use super::reach_probe::dial_string;
use super::roster::{h_find, h_lobby};
use super::{
    build_rows, drop_lobby, h_heartbeat, h_join, h_leave, h_visibility, lobbies_snapshot, Lobby, MasterState,
    MAX_LOBBIES_GLOBAL,
};
use crate::common::captured;
use crate::lobby_proof::blob;
use crate::version_gate::MIN_PROVED_PROTO;
use ring::rand::SystemRandom;
use ring::signature::{Ed25519KeyPair, KeyPair};
use serde_json::{json, Value};
use std::time::{Duration, Instant};

const NAME: &str = "master.multivoid.dev";
const IP: &str = "198.51.100.9";

fn ident(n: usize) -> String {
    format!("gen:{n:064x}")
}

fn ip(n: usize) -> String {
    format!("198.51.100.{}", n + 1)
}

fn ctx() -> HostCtx<'static> {
    HostCtx::test(Instant::now(), &[], 0, &[])
}

/// An unproved Direct create of host `n`, from its own address.
fn body(n: usize) -> Value {
    json!({"name": "t", "game": "0.9.0n", "proto": 216, "identity": ident(n), "conn": "direct",
           "direct_port": 7000 + n as i64})
}

fn create(state: &mut MasterState, n: usize) -> Value {
    let (status, answer) = h_host(state, &ctx(), &ip(n), &body(n));
    assert_eq!(status, 200, "{answer}");
    answer
}

fn text(v: &Value) -> &str {
    v.as_str().expect("a string field")
}

/// `POST /v1/join {code}` as `from` sent it.
fn join_code(state: &mut MasterState, from: &str, typed: &str) -> (u16, Value) {
    route_join(state, &ctx(), from, &json!({"code": typed}))
}

struct Key {
    ident: String,
    kp: Ed25519KeyPair,
}

fn key() -> Key {
    let pkcs8 = Ed25519KeyPair::generate_pkcs8(&SystemRandom::new()).unwrap();
    let kp = Ed25519KeyPair::from_pkcs8(pkcs8.as_ref()).unwrap();
    Key { ident: format!("gen:{}", hex(kp.public_key().as_ref())), kp }
}

fn hex(bytes: &[u8]) -> String {
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

/// A create that signs for `k` through the real challenge, so the row is proved, under `secret`.
fn proved_create(state: &mut MasterState, secret: &[u8], k: &Key, from: &str, port: i64, extra: Value) -> (u16, Value) {
    let names = vec![NAME.to_string()];
    let now = Instant::now();
    let nonce = text(&h_challenge(state, NO_RELAYS, now, from).1["nonce"]).to_string();
    let proof = hex(k.kp.sign(&blob(&k.ident, &nonce, NAME)).as_ref());
    let mut body = json!({"name": "t", "game": "0.9.0n", "proto": MIN_PROVED_PROTO, "identity": k.ident,
                          "conn": "direct", "direct_port": port, "nonce": nonce, "proof": proof});
    body.as_object_mut().unwrap().extend(extra.as_object().unwrap().clone());
    let mut ctx = HostCtx::test(now, &names, 0, &[]);
    ctx.code_secret = secret;
    h_host(state, &ctx, from, &body)
}

#[test]
fn every_create_is_told_a_code_of_the_alphabet_and_its_tag_and_no_two_rows_share_one() {
    let mut state = MasterState::new();
    let mut seen = std::collections::HashSet::new();
    for n in 0..40 {
        let answer = create(&mut state, n);
        let code = text(&answer["code"]);
        assert_eq!(code.len(), 8, "{code}");
        assert!(code.bytes().all(|b| ALPHABET.contains(&b)), "{code} left the alphabet");
        assert!(tag_ok(&TEST_CODE_SECRET, code, &ident(n), text(&answer["codeTag"])), "the tag did not verify");
        assert!(seen.insert(code.to_string()), "{code} was issued twice");
        let sid = text(&answer["sessionId"]);
        assert_eq!(state.code_index.get(code).map(String::as_str), Some(sid));
        assert_eq!(state.lobbies[sid].code, code);
    }
    assert_eq!(state.code_index.len(), 40);
}

#[test]
fn a_code_is_in_no_list_no_detail_and_no_find() {
    let mut state = MasterState::new();
    let mut b = body(1);
    b["names"] = json!(true);
    b["players"] = json!([{"n": "zedder", "h": true, "s": 3}]);
    let (status, answer) = h_host(&mut state, &ctx(), &ip(1), &b);
    assert_eq!(status, 200);
    mark_all_reached(&mut state);
    let (code, code_tag, id) = (text(&answer["code"]).to_string(), text(&answer["codeTag"]).to_string(), answer["lobbyId"].clone());
    let from = "203.0.113.77";
    let list = String::from_utf8(lobbies_snapshot(&mut state).to_vec()).unwrap();
    let rows = serde_json::to_string(&build_rows(&state)).unwrap();
    let detail = h_lobby(&mut state, Instant::now(), from, &json!({"id": id}));
    let find = h_find(&mut state, from, &json!({"nick": "zedder"}));
    let by_id = h_join(&mut state, NO_RELAYS, from, &json!({"lobbyId": id}));
    // Each of these answered with the row, so a missing code is a fact about them.
    assert!(list.contains(text(&id)) && rows.contains(text(&id)));
    assert_eq!(detail.0, 200);
    assert_eq!(find.1["ids"], json!([id]));
    assert_eq!(by_id.0, 200);
    for said in [list, rows, detail.1.to_string(), find.1.to_string(), by_id.1.to_string()] {
        assert!(!said.contains(&code) && !said.contains(&code_tag), "a code reached a stranger: {said}");
    }
}

#[test]
fn a_code_join_answers_as_a_join_by_id_for_a_direct_row_and_a_brokered_row() {
    let mut state = MasterState::new();
    let direct = create(&mut state, 1);
    let mut p2p_body = body(2);
    let fields = p2p_body.as_object_mut().unwrap();
    fields.remove("conn");
    fields.remove("direct_port");
    let (status, p2p) = h_host(&mut state, &ctx(), &ip(2), &p2p_body);
    assert_eq!(status, 200, "{p2p}");
    let from = "203.0.113.5";
    let by_id = route_join(&mut state, &ctx(), from, &json!({"lobbyId": direct["lobbyId"]}));
    let by_code = join_code(&mut state, from, text(&direct["code"]));
    assert_eq!(by_id.0, 200);
    assert_eq!(by_code, by_id, "a Direct row's code join differs from its id join");
    assert_eq!(by_code.1["addr"], dial_string(&ip(1), 7001));
    let by_id = h_join(&mut state, NO_RELAYS, from, &json!({"lobbyId": p2p["lobbyId"]}));
    let by_code = join_code(&mut state, from, text(&p2p["code"]));
    assert_eq!((by_id.0, by_code.0), (200, 200));
    for field in ["sessionId", "hostIdentity", "conn", "signalingUrl"] {
        assert_eq!(by_code.1[field], by_id.1[field], "{field} differs");
    }
    let keys = |v: &Value| v.as_object().unwrap().keys().cloned().collect::<Vec<_>>();
    assert_eq!(keys(&by_code.1), keys(&by_id.1), "the two answers carry different fields");
    assert_eq!(by_code.1["conn"], "p2p");
}

#[test]
fn a_hidden_row_is_refused_by_its_id_and_joined_by_its_code() {
    let mut state = MasterState::new();
    let mut b = body(1);
    b["listed"] = json!(false);
    let (status, hidden) = h_host(&mut state, &ctx(), &ip(1), &b);
    assert_eq!(status, 200);
    let unknown = h_join(&mut state, NO_RELAYS, "203.0.113.1", &json!({"lobbyId": "0123456789abcdef"}));
    let refused = h_join(&mut state, NO_RELAYS, "203.0.113.2", &json!({"lobbyId": hidden["lobbyId"]}));
    assert_eq!(refused, (404, json!({"error": "lobby not found"})));
    assert_eq!(refused, unknown, "a hidden id answered differently from an unknown one");
    let by_code = join_code(&mut state, "203.0.113.3", text(&hidden["code"]));
    assert_eq!(by_code.0, 200, "{:?}", by_code);
    assert_eq!(by_code.1["addr"], dial_string(&ip(1), 7001));
    // The same row once it is reached and shown, then hidden by its host again: still the code's alone.
    let shown = create(&mut state, 2);
    mark_all_reached(&mut state);
    let body = json!({"lobbyId": shown["lobbyId"], "token": shown["token"], "listed": false});
    assert_eq!(h_visibility(&mut state, IP, &body).0, 200);
    assert_eq!(h_join(&mut state, NO_RELAYS, "203.0.113.4", &json!({"lobbyId": shown["lobbyId"]})).0, 404);
    assert_eq!(join_code(&mut state, "203.0.113.5", text(&shown["code"])).0, 200);
    assert_eq!(build_rows(&state).len(), 0, "a hidden row was listed");
}

#[test]
fn an_unknown_a_dangling_and_a_malformed_code_answer_alike() {
    let mut state = MasterState::new();
    let live = create(&mut state, 1);
    let other = create(&mut state, 2);
    state.code_index.insert("YYYY3333".into(), "no-such-session".into());
    state.code_index.insert("XXXX4444".into(), text(&other["sessionId"]).to_string());
    let miss = (404, json!({"error": "no such code"}));
    for (n, typed) in ["ZZZZ2222", "YYYY3333", "XXXX4444", "zzzz-2222"].into_iter().enumerate() {
        assert_eq!(join_code(&mut state, &format!("203.0.113.{}", n + 1), typed), miss, "'{typed}'");
    }
    assert!(!state.code_index.contains_key("YYYY3333"), "a dangling entry was kept");
    assert!(!state.code_index.contains_key("XXXX4444"), "an entry that names a row with another code was kept");
    assert!(state.code_index.contains_key(text(&other["code"])), "the row lost its own entry");
    let bad = (400, json!({"error": "bad code"}));
    let typed = [json!(""), json!("ABC"), json!(12345678), json!(null), json!("0000-0000"), json!("AAAAAAAAAA"),
                 json!(["ABCD2345"]), json!("\u{410}\u{412}\u{421}\u{414}2345")];
    for (n, code) in typed.into_iter().enumerate() {
        let from = format!("203.0.113.{}", n + 20);
        assert_eq!(route_join(&mut state, &ctx(), &from, &json!({"code": code})), bad, "{code}");
    }
    // Both doors at once, each a perfectly good one.
    let both = json!({"lobbyId": live["lobbyId"], "code": live["code"]});
    assert_eq!(route_join(&mut state, &ctx(), "203.0.113.40", &both), bad);
    // The four misses are counted and said once, as a count; the malformed ones are not misses.
    assert_eq!(state.code_misses, 4);
    assert_eq!(miss_line(&mut state).as_deref(), Some("join code: 4 codes matched no lobby since the last sweep"));
    assert_eq!(miss_line(&mut state), None);
}

#[test]
fn the_address_class_counts_every_request_and_leaves_the_id_join_alone() {
    let mut state = MasterState::new();
    let live = create(&mut state, 1);
    let (code, id) = (text(&live["code"]).to_string(), live["lobbyId"].clone());
    let from = "203.0.113.9";
    for i in 0..RL_JOIN_CODE.1 {
        let typed = match i % 3 {
            0 => code.as_str(), // a hit
            1 => "ZZZZ2222",    // a miss
            _ => "nope",        // malformed
        };
        assert_ne!(join_code(&mut state, from, typed).0, 429, "refused early, at {i}");
    }
    assert_eq!(join_code(&mut state, from, &code), (429, json!({"error": "rate"})), "the eleventh request passed");
    assert_eq!(join_code(&mut state, from, "nope"), (429, json!({"error": "rate"})), "a full class answered a malformed code");
    // The id join's own class was never touched by the code requests, and runs out on its own count.
    for i in 0..20 {
        assert_eq!(route_join(&mut state, &ctx(), from, &json!({"lobbyId": id})).0, 200, "id join {i}");
    }
    assert_eq!(route_join(&mut state, &ctx(), from, &json!({"lobbyId": id})).0, 429);
    // Another address's class is its own.
    assert_eq!(join_code(&mut state, "203.0.113.10", &code).0, 200);
    assert_eq!(state.code_misses, 3, "something other than a miss was counted");
}

#[test]
fn only_a_miss_spends_the_master_wide_budget_and_the_address_class_is_asked_first() {
    let mut state = MasterState::new();
    let live = create(&mut state, 1);
    let code = text(&live["code"]).to_string();
    let mut small = ctx();
    small.code_miss_per_min = 3;
    let join = |state: &mut MasterState, ctx: &HostCtx, n: usize, typed: &str| {
        route_join(state, ctx, &format!("203.0.113.{n}"), &json!({"code": typed}))
    };
    // A streamer's viewers: hits from fifty addresses spend nothing.
    for n in 1..=50 {
        assert_eq!(join(&mut state, &small, n, &code).0, 200, "viewer {n} was refused");
    }
    for n in 51..=53 {
        assert_eq!(join(&mut state, &small, n, "ZZZZ2222").0, 404, "miss {n}");
    }
    // Spent: every well-formed lookup answers the same, a live code too; a malformed one never reached it.
    let busy = (429, json!({"error": "busy"}));
    assert_eq!(join(&mut state, &small, 54, &code), busy);
    assert_eq!(join(&mut state, &small, 55, "ZZZZ2222"), busy);
    assert_eq!(join(&mut state, &small, 56, "nope").0, 400);
    assert_eq!(state.code_misses, 3, "a refusal was counted as a miss");
    // The address's own class is asked first: an address past its limit is told `rate`, not `busy`.
    for _ in 0..RL_JOIN_CODE.1 {
        join(&mut state, &small, 60, "nope");
    }
    assert_eq!(join(&mut state, &small, 60, &code), (429, json!({"error": "rate"})));
    // A minute on, the window has slid and lookups answer again.
    let mut later = ctx();
    later.code_miss_per_min = 3;
    later.now = small.now + Duration::from_secs(61);
    assert_eq!(join(&mut state, &later, 61, &code).0, 200);
}

#[test]
fn a_same_key_create_keeps_its_code_and_another_keys_replace_of_its_place_draws_a_new_one() {
    let (mut state, k1, k2) = (MasterState::new(), key(), key());
    let (status, first) = proved_create(&mut state, &TEST_CODE_SECRET, &k1, IP, 7000, json!({}));
    assert_eq!(status, 200, "{first}");
    let code = text(&first["code"]).to_string();
    // The same key again, at the same place and then at another port: one row, one code, one tag.
    for port in [7000, 7001] {
        let (_, again) = proved_create(&mut state, &TEST_CODE_SECRET, &k1, IP, port, json!({}));
        assert_eq!((&again["code"], &again["codeTag"]), (&first["code"], &first["codeTag"]), "port {port}");
        assert_eq!((state.lobbies.len(), state.code_index.len()), (1, 1));
        assert_eq!(state.code_index[&code], text(&again["sessionId"]));
    }
    // Another key naming that address and port replaces the row and gets its own code.
    let (_, theirs) = proved_create(&mut state, &TEST_CODE_SECRET, &k2, IP, 7001, json!({}));
    assert_ne!(theirs["code"], first["code"]);
    assert_ne!(theirs["lobbyId"], first["lobbyId"], "a different key inherited the public id");
    assert_eq!(join_code(&mut state, "203.0.113.1", &code), (404, json!({"error": "no such code"})));
    assert_eq!(join_code(&mut state, "203.0.113.2", text(&theirs["code"])).0, 200);
    assert_eq!((state.lobbies.len(), state.code_index.len()), (1, 1));
}

#[test]
fn a_carried_code_is_kept_after_a_restart_for_its_own_proved_key_and_secret_only() {
    let (k1, k2) = (key(), key());
    let (_, first) = proved_create(&mut MasterState::new(), &TEST_CODE_SECRET, &k1, IP, 7000, json!({}));
    let (code, tag1) = (text(&first["code"]).to_string(), text(&first["codeTag"]).to_string());
    // A restart: a master with nothing in memory and the same secret keeps the code the host carries.
    let mut after = MasterState::new();
    let (_, kept) = proved_create(&mut after, &TEST_CODE_SECRET, &k1, IP, 7000, json!({"code": code, "codeTag": tag1}));
    assert_eq!((text(&kept["code"]), text(&kept["codeTag"])), (code.as_str(), tag1.as_str()));
    assert_eq!(join_code(&mut after, "203.0.113.1", &code).0, 200, "the carried code did not join");
    // Each of these is given a fresh code in the same shape, never an error and never the carried one.
    let mut corrupted = tag1.clone();
    corrupted.replace_range(63.., if tag1.ends_with('0') { "1" } else { "0" });
    let lower = code.to_lowercase();
    let (own, other): (&[u8], &[u8]) = (&TEST_CODE_SECRET, &[0x11u8; 32]);
    let cases: Vec<(&str, Value, &[u8])> = vec![
        ("another key's tag", json!({"code": code, "codeTag": tag(own, &code, &k2.ident)}), own),
        ("a corrupted tag", json!({"code": code, "codeTag": corrupted}), own),
        ("no tag", json!({"code": code}), own),
        ("a lower-case code", json!({"code": lower, "codeTag": tag(own, &lower, &k1.ident)}), own),
        ("a short code", json!({"code": "ABC", "codeTag": tag(own, "ABC", &k1.ident)}), own),
        ("another master's secret", json!({"code": code, "codeTag": tag1}), other),
    ];
    for (why, carried, secret) in cases {
        let (status, got) = proved_create(&mut MasterState::new(), secret, &k1, IP, 7000, carried);
        assert_eq!(status, 200, "{why}: {got}");
        let fresh = text(&got["code"]);
        assert_ne!(fresh, code, "{why}: the carried code was kept");
        assert!(fresh.len() == 8 && fresh.bytes().all(|b| ALPHABET.contains(&b)), "{why}: {fresh}");
        assert!(tag_ok(secret, fresh, &k1.ident, text(&got["codeTag"])), "{why}: the fresh tag does not verify");
    }
    // An unproved create names a key it has not shown it holds, so a tag it carries counts for nothing.
    let mut unproved = body(1);
    unproved["code"] = json!("ABCD2345");
    unproved["codeTag"] = json!(tag(&TEST_CODE_SECRET, "ABCD2345", &ident(1)));
    let (_, got) = h_host(&mut MasterState::new(), &ctx(), &ip(1), &unproved);
    assert_ne!(got["code"], "ABCD2345", "an unproved create kept a carried code");
    // A code another live row holds is not taken, whoever's tag it carries.
    let mut state = MasterState::new();
    let (_, holder) = proved_create(&mut state, &TEST_CODE_SECRET, &k2, "198.51.100.8", 7100, json!({}));
    let held = text(&holder["code"]).to_string();
    let theirs = json!({"code": held, "codeTag": tag(&TEST_CODE_SECRET, &held, &k1.ident)});
    let (_, got) = proved_create(&mut state, &TEST_CODE_SECRET, &k1, IP, 7000, theirs);
    assert_ne!(text(&got["code"]), held);
    assert_eq!(state.code_index[&held], text(&holder["sessionId"]), "the holder lost its code");
}

#[test]
fn a_renewal_ends_the_old_code_at_once_and_wins_over_the_code_a_host_still_carries() {
    let (mut state, k) = (MasterState::new(), key());
    let (_, first) = proved_create(&mut state, &TEST_CODE_SECRET, &k, IP, 7000, json!({}));
    let old = text(&first["code"]).to_string();
    let sid = text(&first["sessionId"]).to_string();
    // A wrong token renews nothing.
    let wrong = json!({"sessionId": first["sessionId"], "token": "nope"});
    assert_eq!(h_code_renew(&mut state, &ctx(), IP, &wrong), (403, json!({"error": "unknown session or bad token"})));
    assert_eq!(join_code(&mut state, "203.0.113.1", &old).0, 200, "a refused renewal ended the code");
    let own = json!({"sessionId": first["sessionId"], "token": first["token"]});
    let (status, fresh) = h_code_renew(&mut state, &ctx(), IP, &own);
    assert_eq!(status, 200, "{fresh}");
    let new = text(&fresh["code"]).to_string();
    assert_ne!(new, old);
    assert!(tag_ok(&TEST_CODE_SECRET, &new, &k.ident, text(&fresh["codeTag"])));
    assert_eq!(join_code(&mut state, "203.0.113.2", &old), (404, json!({"error": "no such code"})));
    assert_eq!(join_code(&mut state, "203.0.113.3", &new).0, 200);
    assert_eq!((state.code_index.len(), state.lobbies[&sid].code.as_str()), (1, new.as_str()));
    // A host that missed the answer re-creates carrying the old code and its still valid tag: the row's live
    // code is the one it keeps.
    let carried = json!({"code": old, "codeTag": first["codeTag"]});
    let (_, again) = proved_create(&mut state, &TEST_CODE_SECRET, &k, IP, 7000, carried);
    assert_eq!(text(&again["code"]), new);
    assert_eq!(join_code(&mut state, "203.0.113.4", &old).0, 404);
}

#[test]
fn a_renewal_while_a_probe_is_out_keeps_the_row_and_its_result_applies() {
    // A renewal changes the code and nothing a probe is about, so it keeps the row's generation.
    let mut state = MasterState::new();
    let created = create(&mut state, 1);
    let own = json!({"sessionId": created["sessionId"], "token": created["token"]});
    let mut started = own.clone();
    started["started"] = json!(true);
    assert_eq!(h_heartbeat(&mut state, &ctx(), &ip(1), &started).0, 200);
    let job = tick(&mut state, Instant::now()).remove(0);
    let sid = text(&created["sessionId"]).to_string();
    assert!(state.lobbies[&sid].check.in_flight);
    let (status, fresh) = h_code_renew(&mut state, &ctx(), &ip(1), &own);
    assert_eq!(status, 200, "{fresh}");
    assert_eq!(state.lobbies[&sid].generation, job.generation, "a renewal drew the row a new generation");
    assert!(apply(&mut state, &job, Outcome::Reached, Instant::now()), "the probe's result was discarded");
    release(&mut state, &job);
    assert!(state.lobbies[&sid].reached);
    assert_eq!(state.lobbies[&sid].code, text(&fresh["code"]), "the result undid the renewal");
}

#[test]
fn every_way_a_row_leaves_takes_its_code_with_it() {
    let mut state = MasterState::new();
    // /v1/leave
    let a = create(&mut state, 1);
    let own = json!({"sessionId": a["sessionId"], "token": a["token"]});
    assert_eq!(h_leave(&mut state, IP, &own).0, 200);
    assert!(state.code_index.is_empty(), "leave kept the code");
    // drop_lobby itself
    let b = create(&mut state, 2);
    drop_lobby(&mut state, text(&b["sessionId"]), text(&b["lobbyId"]));
    assert!(state.code_index.is_empty(), "drop_lobby kept the code");
    // the expiry of a row the master never reached
    create(&mut state, 3);
    tick(&mut state, Instant::now() + NEVER_STARTED_EXPIRY + Duration::from_secs(1));
    assert!(state.lobbies.is_empty(), "the unreached row outlived its window");
    assert!(state.code_index.is_empty(), "expiry kept the code");
    // a beat of an identity the operator blocked
    let c = create(&mut state, 4);
    let blocked = [ident(4)];
    let beat = json!({"sessionId": c["sessionId"], "token": c["token"]});
    let ctx = HostCtx::test(Instant::now(), &[], 0, &blocked);
    assert_eq!(h_heartbeat(&mut state, &ctx, IP, &beat).0, 403);
    assert!(state.code_index.is_empty(), "a blocked beat kept the code");
    // the eviction of the stalest row at the global cap
    let d = create(&mut state, 5);
    for i in 0..MAX_LOBBIES_GLOBAL - 1 {
        let mut lo = Lobby::new(&format!("10.{}.{}.1", i / 250, i % 250));
        lo.last_seen = Instant::now() + Duration::from_secs(60) + Duration::from_millis(i as u64);
        state.lobby_by_public.insert(lo.lobby_id.clone(), lo.session_id.clone());
        state.lobbies.insert(lo.session_id.clone(), lo);
    }
    evict_if_full(&mut state);
    assert!(!state.lobbies.contains_key(text(&d["sessionId"])), "the stalest row was not the one evicted");
    assert!(state.code_index.is_empty(), "an eviction kept the code");
    // An index entry that now names another row is not the dropped row's to remove.
    let e = create(&mut state, 6);
    let code = text(&e["code"]).to_string();
    state.code_index.insert(code.clone(), "another-session".into());
    drop_lobby(&mut state, text(&e["sessionId"]), text(&e["lobbyId"]));
    assert_eq!(state.code_index.get(&code).map(String::as_str), Some("another-session"));
}

#[test]
fn no_log_line_carries_a_code_character() {
    let k = key();
    let typed_misses = ["QQQQ-WWWW", "kkkk-mmmm", "ZZZZ2222"];
    let (secrets, lines) = captured::run(|| {
        let mut state = MasterState::new();
        let mut secrets: Vec<String> = Vec::new();
        let (_, a) = proved_create(&mut state, &TEST_CODE_SECRET, &k, IP, 7000, json!({}));
        let b = create(&mut state, 1);
        for answer in [&a, &b] {
            secrets.push(text(&answer["code"]).to_string());
            secrets.push(text(&answer["codeTag"]).to_string());
        }
        let hit = join_code(&mut state, "203.0.113.1", text(&a["code"]));
        assert_eq!(hit.0, 200);
        let dashed = format!("{}-{}", &text(&b["code"])[..4], &text(&b["code"])[4..]);
        assert_eq!(join_code(&mut state, "203.0.113.2", &dashed.to_lowercase()).0, 200);
        for (n, typed) in typed_misses.iter().enumerate() {
            assert_eq!(join_code(&mut state, &format!("203.0.113.{}", n + 3), typed).0, 404);
        }
        join_code(&mut state, "203.0.113.9", "not a code");
        let own = json!({"sessionId": a["sessionId"], "token": a["token"]});
        let (_, renewed) = h_code_renew(&mut state, &ctx(), IP, &own);
        secrets.push(text(&renewed["code"]).to_string());
        secrets.push(text(&renewed["codeTag"]).to_string());
        // A restart's create that carries the code, a leave, and the sweeper's count.
        let (_, again) = proved_create(&mut MasterState::new(), &TEST_CODE_SECRET, &k, IP, 7000, json!({"code": a["code"], "codeTag": a["codeTag"]}));
        secrets.push(text(&again["code"]).to_string());
        h_leave(&mut state, IP, &own);
        if let Some(line) = miss_line(&mut state) {
            crate::common::log(&line);
        }
        secrets
    });
    assert!(lines.iter().any(|l| l.starts_with("join ")), "the join was not logged at all: {lines:?}");
    assert!(lines.iter().any(|l| l.starts_with("code renewed for ")), "{lines:?}");
    assert!(lines.iter().any(|l| l.contains("3 codes matched no lobby")), "{lines:?}");
    let mut pieces: Vec<String> = Vec::new();
    for s in &secrets {
        pieces.push(s.clone());
        if s.len() == 8 {
            pieces.extend([s[..4].to_string(), s[4..].to_string(), format!("{}-{}", &s[..4], &s[4..])]);
        }
    }
    for typed in typed_misses {
        pieces.extend(typed.to_uppercase().split('-').map(str::to_string));
        pieces.extend(typed.to_lowercase().split('-').map(str::to_string));
    }
    for line in &lines {
        for piece in &pieces {
            assert!(!line.contains(piece.as_str()), "a log line carries '{piece}': {line}");
        }
    }
}
