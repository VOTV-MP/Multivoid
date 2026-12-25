//! The roster facts: what a host's create and beat carry beyond the session, and the detail and find
//! routes that serve them. The clock is injected everywhere a time matters.

use super::host::{h_host, HostCtx};
use super::reach::{mark_all_reached, mark_reached};
use super::roster::{apply_facts, fold, h_find, h_lobby};
use super::{build_rows, h_browse, h_heartbeat, listed_lobbies, Lobby, MasterState, RL_FIND, RL_FIND_ALL, RL_LOBBY};
use crate::common::{captured, clamp_bytes};
use serde_json::{json, Value};
use std::time::{Duration, Instant};

const IP: &str = "198.51.100.1";

fn ctx(now: Instant) -> HostCtx<'static> {
    HostCtx::test(now, &[], 0, &[])
}

/// A clock far enough past the process start that `now - 31 days of seconds` never underflows.
fn clock() -> Instant {
    Instant::now() + Duration::from_secs(10_000_000)
}

/// One lobby in the table, reached (these tests read what a shown row serves; the unreached case is
/// `tests_reach`); its session id, host token and public id.
fn lobby(state: &mut MasterState, ip: &str) -> (String, String, String) {
    let lo = Lobby::new(ip);
    let ids = (lo.session_id.clone(), lo.token.clone(), lo.lobby_id.clone());
    state.lobby_by_public.insert(lo.lobby_id.clone(), lo.session_id.clone());
    state.lobbies.insert(lo.session_id.clone(), lo);
    mark_reached(state, &ids.0);
    ids
}

fn beat(state: &mut MasterState, now: Instant, ids: &(String, String, String), extra: Value) -> (u16, Value) {
    let mut body = json!({"sessionId": ids.0, "token": ids.1});
    body.as_object_mut().unwrap().extend(extra.as_object().unwrap().clone());
    h_heartbeat(state, &ctx(now), IP, &body)
}

fn detail(state: &mut MasterState, now: Instant, ids: &(String, String, String)) -> (u16, Value) {
    h_lobby(state, now, IP, &json!({"id": ids.2}))
}

fn names(list: &[&str]) -> Value {
    Value::Array(list.iter().enumerate().map(|(i, n)| json!({"n": n, "s": 10 * i, "h": i == 0})).collect())
}

fn row_of<'a>(rows: &'a [Value], ids: &(String, String, String)) -> &'a Value {
    rows.iter().find(|r| r["lobbyId"] == ids.2.as_str()).expect("the row is listed")
}

#[test]
fn an_old_host_leaves_every_field_unset() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    assert_eq!(beat(&mut state, now, &ids, json!({"players_cur": 2})).0, 200);
    let rows = build_rows(&state);
    let row = row_of(&rows, &ids);
    for key in ["day", "mode", "custom", "cheats", "desc", "players", "names"] {
        assert!(row.get(key).is_none(), "an old host's row carries {key}");
    }
    let (status, answer) = detail(&mut state, now, &ids);
    assert_eq!(status, 200);
    assert_eq!(answer["names_known"], false);
    assert_eq!(answer["players"], json!([]));
    assert_eq!(answer["desc"], "");
}

#[test]
fn a_host_that_sends_its_facts_has_them_in_the_row() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, now, &ids, json!({"day": 14, "mode": 4, "custom": true}));
    let rows = build_rows(&state);
    let row = row_of(&rows, &ids);
    assert_eq!((row["day"].as_i64(), row["mode"].as_i64(), row["custom"].as_bool()), (Some(14), Some(4), Some(true)));
    assert!(row.get("desc").is_none() && row.get("players").is_none(), "the row carries a nick or a description");
    // Out of range: a day is clamped, a mode reads "not sent", a malformed one keeps what is stored.
    beat(&mut state, now, &ids, json!({"day": 9_999_999, "mode": 8, "custom": null}));
    let rows = build_rows(&state);
    let row = row_of(&rows, &ids);
    assert_eq!(row["day"], 100_000);
    assert!(row.get("mode").is_none(), "a mode past the enum was taken");
    assert_eq!(row["custom"], true);
    beat(&mut state, now, &ids, json!({"day": "5", "mode": "x"}));
    let rows = build_rows(&state);
    assert_eq!(row_of(&rows, &ids)["day"], 5, "\"5\" reads 5 through as_int");
}

#[test]
fn a_create_carries_the_facts_too() {
    let mut state = MasterState::new();
    let body = json!({"name": "t", "game": "0.9.0n", "proto": 216, "identity": format!("gen:{}", "ab01cd23".repeat(8)),
                      "conn": "direct", "direct_port": 7777, "day": 3, "mode": 0, "custom": false, "desc": "hi",
                      "names": true, "players": names(&["Host"])});
    let (status, answer) = h_host(&mut state, &ctx(clock()), IP, &body);
    assert_eq!(status, 200, "{answer}");
    mark_all_reached(&mut state);
    let rows = build_rows(&state);
    assert_eq!((rows[0]["day"].as_i64(), rows[0]["mode"].as_i64(), rows[0]["custom"].as_bool()), (Some(3), Some(0), Some(false)));
    let (_, shown) = h_lobby(&mut state, clock(), IP, &json!({"id": answer["lobbyId"]}));
    assert_eq!((shown["desc"].as_str(), shown["players"][0]["n"].as_str()), (Some("hi"), Some("Host")));
}

#[test]
fn caps_cut_a_nick_and_a_description() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let long_nick: String = "\u{1D538}".repeat(30); // 4 bytes each
    let desc = format!("one\ntwo\tthree{}", "x".repeat(400));
    beat(&mut state, now, &ids, json!({"names": true, "desc": desc,
        "players": [{"n": long_nick, "s": 1}, {"n": "é".repeat(30), "s": 1}, {"n": "  ", "s": 1}, 7, {"s": 3}]}));
    let (_, answer) = detail(&mut state, now, &ids);
    let shown = answer["players"].as_array().unwrap();
    assert_eq!(shown.len(), 2, "a nameless entry or a non-object was kept");
    assert_eq!(shown[0]["n"].as_str().unwrap().chars().count(), 20);
    assert!(shown[0]["n"].as_str().unwrap().len() <= 80);
    assert_eq!(shown[1]["n"].as_str().unwrap().chars().count(), 20);
    let desc = answer["desc"].as_str().unwrap();
    assert_eq!(desc.len(), 240);
    assert!(desc.starts_with("one two three"), "a line break or a tab was dropped, not made a space: {desc}");
}

#[test]
fn a_nameless_host_is_kept_and_a_nameless_guest_is_not() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, now, &ids, json!({"names": true,
        "players": [{"n": "", "s": 5, "h": 1}, {"n": "", "s": 4}, {"n": "Ann", "s": 3}, {"n": "  ", "s": 2, "h": 1}]}));
    let (_, answer) = detail(&mut state, now, &ids);
    let shown = answer["players"].as_array().unwrap();
    assert_eq!(shown.len(), 2, "{answer}");
    assert_eq!((shown[0]["n"].as_str(), shown[0]["h"].as_bool()), (Some(""), Some(true)));
    assert_eq!((shown[1]["n"].as_str(), shown[1]["h"].as_bool()), (Some("Ann"), None));
    // The empty name is never a hit: the query is three characters or more.
    let (status, found) = h_find(&mut state, IP, &json!({"nick": "ann"}));
    assert_eq!((status, found["ids"].as_array().map(|a| a.len())), (200, Some(1)));
}

#[test]
fn clamp_bytes_never_splits_a_code_point_at_any_cut() {
    let text = "a\u{e9}\u{20ac}\u{1D538}z";
    for max in 0..=text.len() + 3 {
        let cut = clamp_bytes(text, max);
        assert!(cut.len() <= max, "cut {max} gave {} bytes", cut.len());
        assert!(text.starts_with(&cut));
        let longest = (0..=max.min(text.len())).rev().find(|&k| text.is_char_boundary(k)).unwrap();
        assert_eq!(cut.len(), longest, "cut {max} stopped short of the last boundary");
    }
    assert_eq!(clamp_bytes("", 0), "");
}

#[test]
fn the_names_switch_fails_closed() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let shown = |state: &mut MasterState| detail(state, now, &ids).1;
    beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Host", "Guest"])}));
    let answer = shown(&mut state);
    assert_eq!((answer["names_hidden"].clone(), answer["players"].as_array().map(Vec::len)), (json!(false), Some(2)));
    assert_eq!(answer["players"][0]["h"], true, "the host's entry is marked");
    assert!(answer["players"][1].get("h").is_none());
    // Each of these hides AND clears; the list is not held back for a later `true`.
    let hiding = [json!({"names": false}), json!({}), json!({"names": "true"}), json!({"names": 1}), json!({"names": null})];
    for body in hiding {
        beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Host", "Guest"])}));
        beat(&mut state, now, &ids, body.clone());
        let answer = shown(&mut state);
        assert_eq!(answer["names_hidden"], true, "{body} did not hide");
        assert_eq!(answer["players"], json!([]), "{body} did not clear");
        assert_eq!(answer["names_known"], true, "a host that spoke is not an old host: {body}");
        assert!(state.lobbies.values().all(|lo| lo.players.as_ref().is_some_and(Vec::is_empty)), "{body} kept a list");
    }
    // `true` un-hides, with the list its beat carries.
    beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Host"])}));
    let answer = shown(&mut state);
    assert_eq!((answer["names_hidden"].clone(), answer["players"].as_array().map(Vec::len)), (json!(false), Some(1)));
}

#[test]
fn a_locked_lobbys_detail_is_hidden() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    state.lobbies.get_mut(&ids.0).unwrap().locked = true;
    beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Host", "Guest"]), "players_cur": 2}));
    let (_, answer) = detail(&mut state, now, &ids);
    assert_eq!((answer["names_hidden"].clone(), answer["players"].clone()), (json!(true), json!([])));
    assert_eq!(h_find(&mut state, IP, &json!({"nick": "guest"})).1["ids"], json!([]), "a locked lobby was found by name");
    assert_eq!(state.lobbies[&ids.0].players_cur, 2, "the count is still served");
}

#[test]
fn a_beat_locks_and_unlocks_a_running_lobby() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let roster = || json!({"names": true, "players": names(&["Host", "Guest"])});
    let found = |state: &mut MasterState| h_find(state, IP, &json!({"nick": "guest"})).1["ids"].clone();
    let row_locked = |state: &MasterState| row_of(&build_rows(state), &ids)["locked"].clone();
    let with = |key: &str, value: bool| {
        let mut body = roster();
        body[key] = json!(value);
        body
    };

    beat(&mut state, now, &ids, roster());
    assert_eq!((row_locked(&state), found(&mut state)), (json!(false), json!([ids.2])));

    beat(&mut state, now, &ids, with("locked", true));
    let (_, answer) = detail(&mut state, now, &ids);
    let shown = (answer["names_hidden"].clone(), answer["players"].clone());
    assert_eq!(shown, (json!(true), json!([])), "names not emptied");
    assert_eq!((row_locked(&state), found(&mut state)), (json!(true), json!([])), "a locked lobby is found by name");

    // A beat that says nothing keeps the lock, and one that says it in no JSON bool says nothing.
    beat(&mut state, now, &ids, roster());
    beat(&mut state, now, &ids, {
        let mut body = roster();
        body["locked"] = json!("false");
        body
    });
    assert_eq!(row_locked(&state), json!(true));

    beat(&mut state, now, &ids, with("locked", false));
    let (_, answer) = detail(&mut state, now, &ids);
    assert_eq!(answer["players"].as_array().map(Vec::len), Some(2), "an unlocked lobby's names are back");
    assert_eq!((row_locked(&state), found(&mut state)), (json!(false), json!([ids.2])));
}

#[test]
fn the_players_are_capped_at_the_limit_and_a_non_array_keeps_the_list() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, now, &ids, json!({"players_max": 2, "names": true, "players": names(&["A", "B", "C", "D", "E"])}));
    let count = |state: &mut MasterState| detail(state, now, &ids).1["players"].as_array().unwrap().len();
    assert_eq!(count(&mut state), 2);
    for junk in [json!("x"), json!(5), json!({"n": "Z"})] {
        beat(&mut state, now, &ids, json!({"names": true, "players": junk}));
        assert_eq!(count(&mut state), 2, "{junk} replaced the stored list");
    }
    beat(&mut state, now, &ids, json!({"names": true, "players": []}));
    assert_eq!(count(&mut state), 0, "an empty array is a list");
}

#[test]
fn a_description_change_is_taken_once_a_minute() {
    let (mut state, t0) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let desc = |state: &mut MasterState, at: Instant| detail(state, at, &ids).1["desc"].as_str().unwrap().to_string();
    beat(&mut state, t0, &ids, json!({"desc": "first"}));
    assert_eq!(desc(&mut state, t0), "first", "the first description waits for nothing");
    beat(&mut state, t0 + Duration::from_secs(30), &ids, json!({"desc": "second"}));
    assert_eq!(desc(&mut state, t0), "first", "a change at +30 s was taken");
    beat(&mut state, t0 + Duration::from_secs(45), &ids, json!({"desc": "second"}));
    assert_eq!(desc(&mut state, t0), "first");
    beat(&mut state, t0 + Duration::from_secs(61), &ids, json!({"desc": "second"}));
    assert_eq!(desc(&mut state, t0), "second", "a change at +61 s was refused");
    // A beat with no description keeps the stored one.
    beat(&mut state, t0 + Duration::from_secs(200), &ids, json!({}));
    assert_eq!(desc(&mut state, t0), "second");
}

#[test]
fn the_time_in_the_game_round_trips_with_the_clock() {
    let (mut state, t0) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, t0, &ids, json!({"names": true, "players": [{"n": "A", "s": 100, "h": true}]}));
    let (_, answer) = detail(&mut state, t0 + Duration::from_secs(5), &ids);
    assert_eq!(answer["players"][0]["s"], 105);
    for huge in [json!(1e30), json!(u64::MAX), json!(-5), json!("x"), json!(null)] {
        beat(&mut state, t0, &ids, json!({"names": true, "players": [{"n": "A", "s": huge}]}));
        let (_, answer) = detail(&mut state, t0, &ids);
        assert!(answer["players"][0]["s"].as_u64().unwrap() <= 2_678_400, "{huge} was taken as sent");
    }
    // A clock that cannot go back that far reads "just joined", not a panic.
    let early = Instant::now();
    let mut lo = Lobby::new(IP);
    lo.players_max = 4;
    apply_facts(&mut lo, &json!({"names": true, "players": [{"n": "A", "s": 2_678_400}]}), early);
    assert!(lo.players.as_ref().is_some_and(|p| p.len() == 1));
}

#[test]
fn an_unlisted_lobby_is_in_no_list_detail_or_find() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Alice"])}));
    assert_eq!(h_find(&mut state, IP, &json!({"nick": "alice"})).1["ids"], json!([ids.2]));
    state.lobbies.get_mut(&ids.0).unwrap().listed = false;
    assert_eq!(build_rows(&state).len(), 0);
    assert_eq!(listed_lobbies(&state).count(), 0);
    let (status, answer) = detail(&mut state, now, &ids);
    assert_eq!((status, answer["error"].as_str()), (404, Some("unknown_lobby")));
    assert_eq!(h_find(&mut state, IP, &json!({"nick": "alice"})).1["ids"], json!([]));
}

#[test]
fn find_wants_three_characters_and_answers_ids_in_a_defined_order() {
    let (mut state, now) = (MasterState::new(), clock());
    let mut made = Vec::new();
    for i in 0..25 {
        let ids = lobby(&mut state, IP);
        let lo = state.lobbies.get_mut(&ids.0).unwrap();
        lo.name = format!("lobby {}", if i < 12 { "b" } else { "a" });
        lo.proved = i % 5 == 0;
        beat(&mut state, now, &ids, json!({"names": true, "players": names(&["Host", "Alice Smith"])}));
        made.push(ids);
    }
    for short in [json!({"nick": "al"}), json!({"nick": "  a "}), json!({"nick": ""}), json!({}), json!({"nick": 5}), json!({"nick": "\n\t"})] {
        let (status, answer) = h_find(&mut state, IP, &short);
        assert_eq!((status, answer["error"].as_str()), (400, Some("bad_query")), "{short}");
    }
    let (status, answer) = h_find(&mut state, "198.51.100.2", &json!({"nick": " ALI "}));
    assert_eq!(status, 200);
    assert_eq!(answer["more"], true);
    let ids: Vec<&str> = answer["ids"].as_array().unwrap().iter().map(|v| v.as_str().unwrap()).collect();
    assert_eq!(ids.len(), 20, "more than 20 ids were answered");
    let row = |id: &str| state.lobbies.values().find(|lo| lo.lobby_id == id).unwrap();
    let key = |id: &str| (!row(id).proved, fold(&row(id).name), id.to_string());
    let mut sorted = ids.clone();
    sorted.sort_by_key(|id| key(id));
    assert_eq!(ids, sorted, "the hits are not in proved, name, id order");
    assert!(row(ids[0]).proved, "a proved lobby does not come first");
    let text = answer.to_string();
    assert!(!text.contains(IP) && !text.contains("Alice"), "the reply carries an address or a nick");
    assert_eq!(answer.as_object().unwrap().len(), 2, "the reply carries more than ids and more");
    // The same search twice reads the same.
    assert_eq!(h_find(&mut state, "198.51.100.3", &json!({"nick": "ali"})).1["ids"], answer["ids"]);
    // A lobby that hides its names is not found, one that is not hidden is.
    state.lobbies.get_mut(&made[0].0).unwrap().names_hidden = true;
    assert_eq!(h_find(&mut state, "198.51.100.4", &json!({"nick": "smith"})).1["ids"].as_array().unwrap().len(), 20);
    for ids in &made {
        beat(&mut state, now, ids, json!({"names": false}));
    }
    assert_eq!(h_find(&mut state, "198.51.100.5", &json!({"nick": "smith"})).1["ids"], json!([]));
}

#[test]
fn the_detail_and_the_find_have_their_own_rate_classes() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    for n in 0..RL_LOBBY.1 {
        assert_eq!(detail(&mut state, now, &ids).0, 200, "detail {n} was refused");
    }
    assert_eq!(detail(&mut state, now, &ids), (429, json!({"error": "rate"})), "request 61 was served");
    for n in 0..RL_FIND.1 {
        assert_eq!(h_find(&mut state, IP, &json!({"nick": "abc"})).0, 200, "find {n} was refused");
    }
    assert_eq!(h_find(&mut state, IP, &json!({"nick": "abc"})).0, 429, "find 11 was served");
    // Neither spent the list's class, and the list's own class is not theirs.
    assert!(h_browse(&mut state, IP).is_some(), "the list was rate limited by the detail or the find");
    assert_eq!(detail(&mut state, now, &ids).0, 429);
}

#[test]
fn the_find_has_a_budget_for_the_whole_master_that_a_refused_address_does_not_spend() {
    let mut state = MasterState::new();
    let address = |n: usize| format!("10.{}.{}.1", n / 250, n % 250);
    // One address spends its own ten and is refused five more times: only the ten reach the master's budget.
    for _ in 0..RL_FIND.1 {
        assert_eq!(h_find(&mut state, IP, &json!({"nick": "abc"})).0, 200);
    }
    for _ in 0..5 {
        assert_eq!(h_find(&mut state, IP, &json!({"nick": "abc"})).0, 429);
    }
    // The rest of the budget goes to other addresses, one find each, none near its own class.
    for n in 0..RL_FIND_ALL.1 - RL_FIND.1 {
        assert_eq!(h_find(&mut state, &address(n), &json!({"nick": "abc"})).0, 200, "find {n} was refused early");
    }
    assert_eq!(
        h_find(&mut state, "10.200.0.1", &json!({"nick": "abc"})),
        (429, json!({"error": "rate"})),
        "a fresh address was served past the master's budget"
    );
    assert!(h_browse(&mut state, "10.200.0.1").is_some(), "the find's budget spent the list's");
}

#[test]
fn a_day_below_one_claims_nothing_and_custom_is_read_as_a_bool_only() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    beat(&mut state, now, &ids, json!({"day": 1, "custom": true}));
    assert_eq!(row_of(&build_rows(&state), &ids)["day"], 1, "the first in-game day is day 1");
    for day in [json!(0), json!(-7), json!("x"), json!(null), json!(false)] {
        beat(&mut state, now, &ids, json!({"day": day, "custom": "false"}));
        let rows = build_rows(&state);
        let row = row_of(&rows, &ids);
        assert_eq!(row["day"], 1, "a day of {day} replaced the stored one");
        assert_eq!(row["custom"], true, "the text \"false\" was taken as an answer");
    }
    beat(&mut state, now, &ids, json!({"custom": 0}));
    assert_eq!(row_of(&build_rows(&state), &ids)["custom"], true, "a number was taken as an answer");
    beat(&mut state, now, &ids, json!({"custom": false}));
    assert_eq!(row_of(&build_rows(&state), &ids)["custom"], false);
}

#[test]
fn cheats_is_read_as_a_bool_only_and_absent_claims_nothing() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let cheats = |state: &MasterState| row_of(&build_rows(state), &ids).get("cheats").cloned();
    beat(&mut state, now, &ids, json!({"day": 1}));
    assert_eq!(cheats(&state), None, "a beat with no cheats word put one in the row");
    beat(&mut state, now, &ids, json!({"cheats": "true"}));
    assert_eq!(cheats(&state), None, "the text \"true\" was taken as an answer");
    beat(&mut state, now, &ids, json!({"cheats": true}));
    assert_eq!(cheats(&state), Some(json!(true)));
    for other in [json!({"cheats": "false"}), json!({"cheats": 0}), json!({"cheats": null}), json!({"day": 2})] {
        beat(&mut state, now, &ids, other.clone());
        assert_eq!(cheats(&state), Some(json!(true)), "{other} replaced the stored answer");
    }
    beat(&mut state, now, &ids, json!({"cheats": false}));
    assert_eq!(cheats(&state), Some(json!(false)));
}

#[test]
fn an_unknown_id_is_a_404_with_its_own_error() {
    let (mut state, now) = (MasterState::new(), clock());
    let (status, answer) = h_lobby(&mut state, now, IP, &json!({"id": "0000000000000000"}));
    assert_eq!((status, answer), (404, json!({"error": "unknown_lobby"})));
    assert_eq!(h_lobby(&mut state, now, IP, &json!({})).0, 400);
}

#[test]
fn no_log_line_names_a_nick_a_query_or_a_description() {
    let mut state = MasterState::new();
    let now = clock();
    let sentinels = ["SENTINELNICK", "SENTINELDESC", "SENTINELQUERY"];
    let ((), lines) = captured::run(|| {
        let create = json!({"name": "t", "game": "0.9.0n", "proto": 216, "identity": format!("gen:{}", "ab01cd23".repeat(8)),
                            "conn": "direct", "direct_port": 7777, "desc": "SENTINELDESC", "names": true,
                            "players": names(&["SENTINELNICK"])});
        let (status, answer) = h_host(&mut state, &ctx(now), IP, &create);
        assert_eq!(status, 200, "{answer}");
        mark_all_reached(&mut state);
        let ids = (
            answer["sessionId"].as_str().unwrap().to_string(),
            answer["token"].as_str().unwrap().to_string(),
            answer["lobbyId"].as_str().unwrap().to_string(),
        );
        let (status, _) = beat(&mut state, now, &ids, json!({"desc": "SENTINELDESC2", "names": true,
            "players": names(&["SENTINELNICK", "SENTINELNICK2"])}));
        assert_eq!(status, 200);
        assert_eq!(detail(&mut state, now, &ids).0, 200);
        let (status, found) = h_find(&mut state, IP, &json!({"nick": "sentinelquery"}));
        assert_eq!((status, found["ids"].as_array().map(Vec::len)), (200, Some(0)));
        let (status, found) = h_find(&mut state, IP, &json!({"nick": "sentinelnick"}));
        assert_eq!((status, found["ids"].as_array().map(Vec::len)), (200, Some(1)));
    });
    assert!(lines.iter().any(|l| l.starts_with("host ")), "the capture saw no line: {lines:?}");
    for line in &lines {
        let lower = line.to_lowercase();
        for sentinel in sentinels {
            assert!(!lower.contains(&sentinel.to_lowercase()), "a log line names {sentinel}: {line}");
        }
    }
}

#[test]
fn a_lobby_whose_key_is_blocked_leaves_the_list_on_its_beat() {
    let (mut state, now) = (MasterState::new(), clock());
    let ids = lobby(&mut state, IP);
    let identity = format!("gen:{}", "cd".repeat(32));
    state.lobbies.get_mut(&ids.0).unwrap().host_identity = identity.clone();
    assert_eq!(beat(&mut state, now, &ids, json!({})).0, 200);
    assert_eq!(build_rows(&state).len(), 1);
    let blocked = [identity];
    let ctx_blocked = HostCtx::test(now, &[], 0, &blocked);
    let body = json!({"sessionId": ids.0, "token": ids.1});
    let (status, answer) = h_heartbeat(&mut state, &ctx_blocked, IP, &body);
    assert_eq!((status, answer["error"].as_str()), (403, Some("blocked")));
    assert_eq!(build_rows(&state).len(), 0, "a blocked lobby is still listed");
    assert!(state.lobbies.is_empty() && state.lobby_by_public.is_empty());
    assert_eq!(detail(&mut state, now, &ids).0, 404);
}

#[test]
fn the_fold_is_a_one_to_one_lowercase() {
    assert_eq!(fold("ALICE \u{c9}"), "alice \u{e9}");
    // U+0130 lowercases to two chars; the fold keeps it rather than change the length.
    assert_eq!(fold("\u{130}").chars().count(), 1);
    assert_eq!(fold("\u{130}"), "\u{130}");
}
