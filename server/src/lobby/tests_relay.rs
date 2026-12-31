//! The relay a lobby's game uses: what the challenge lists, what a create reports, and that the create,
//! every renewal and every join of one lobby mint for one relay.

use super::host::{h_challenge, h_host, HostCtx};
use super::join_code::route_join;
use super::{h_heartbeat, MasterState};
use crate::common::captured;
use crate::ice::{turn_password, Relays, TurnRelay};
use serde_json::{json, Value};
use std::time::{Duration, Instant};

const HOST: &str = "198.51.100.40";
const GUEST: &str = "203.0.113.41";

fn two_relays() -> Relays {
    let relay = |id: &str, address: &str| TurnRelay {
        id: id.into(),
        address: address.into(),
        secret: format!("secret-of-{id}"),
    };
    Relays(vec![relay("us", "192.0.2.1:3478"), relay("eu", "192.0.2.2:3479")])
}

fn ctx(relays: &Relays) -> HostCtx<'_> {
    let mut ctx = HostCtx::test(Instant::now(), &[], 0, &[]);
    ctx.relays = relays;
    ctx
}

/// An unproved brokered create with `extra` beside its fields.
fn create(state: &mut MasterState, relays: &Relays, extra: Value) -> Value {
    let identity = format!("gen:{:064x}", 7);
    let mut body = json!({"name": "t", "game": "0.9.0n", "proto": 216, "identity": identity});
    body.as_object_mut().unwrap().extend(extra.as_object().unwrap().clone());
    let (status, answer) = h_host(state, &ctx(relays), HOST, &body);
    assert_eq!(status, 200, "{answer}");
    answer
}

/// The beat of `created`'s host, holding the credential `held`, on a master that mints at once.
fn beat_that_mints(state: &mut MasterState, relays: &Relays, created: &Value, held: &Value) -> Value {
    let mut ctx = ctx(relays);
    ctx.turn_renew_after = Duration::ZERO;
    let body = json!({"sessionId": created["sessionId"], "token": created["token"], "turn_user": held["user"]});
    let (status, answer) = h_heartbeat(state, &ctx, HOST, &body);
    assert_eq!(status, 200, "{answer}");
    answer
}

/// Whether `turn` is a credential of `relay`: signed with its secret, for its address.
#[track_caller]
fn assert_of(turn: &Value, relay: &TurnRelay) {
    let user = turn["user"].as_str().unwrap_or_else(|| panic!("no credential in {turn}"));
    assert_eq!(turn["pass"], turn_password(&relay.secret, user), "another relay's secret signed it: {turn}");
    let uri = |transport: &str| format!("turn:{}?transport={transport}", relay.address);
    assert_eq!(turn["uris"], json!([uri("udp"), uri("tcp")]));
}

fn joins(state: &mut MasterState, relays: &Relays, created: &Value) -> [Value; 2] {
    [json!({"lobbyId": created["lobbyId"]}), json!({"code": created["code"]})].map(|body| {
        let (status, answer) = route_join(state, &ctx(relays), GUEST, &body);
        assert_eq!(status, 200, "{body}: {answer}");
        answer["turn"].clone()
    })
}

#[test]
fn one_lobby_holds_its_relay_through_the_create_a_new_credential_and_both_joins() {
    let relays = two_relays();
    let eu = &relays.0[1];
    let mut state = MasterState::new();
    let (created, said) = captured::run(|| create(&mut state, &relays, json!({"relay_ms": {"us": 190, "eu": 34}})));
    let id = created["lobbyId"].as_str().unwrap();
    assert!(said.iter().any(|l| l == &format!("host {id} relay=eu us=190 eu=34 wish=-")), "{said:?}");
    assert_of(&created["turn"], eu);

    let (renewed, said) = captured::run(|| beat_that_mints(&mut state, &relays, &created, &created["turn"]));
    // The beat held the record's own credential, so a block in the answer is a mint and not a re-send.
    assert_of(&renewed["turn"], eu);
    assert!(said.iter().any(|l| l.starts_with(&format!("heartbeat {id} turn ")) && l.ends_with(" relay=eu")), "{said:?}");

    for turn in joins(&mut state, &relays, &created) {
        assert_of(&turn, eu);
    }
}

#[test]
fn a_hosts_wish_is_the_relay_it_gets() {
    let relays = two_relays();
    let mut state = MasterState::new();
    let created = create(&mut state, &relays, json!({"relay_ms": {"us": 190, "eu": 34}, "relay_wish": "us"}));
    assert_of(&created["turn"], &relays.0[0]);
}

#[test]
fn a_create_without_the_relay_fields_gets_the_first_relay() {
    let relays = two_relays();
    let us = &relays.0[0];
    let mut state = MasterState::new();
    let created = create(&mut state, &relays, json!({}));
    assert_of(&created["turn"], us);
    assert_of(&beat_that_mints(&mut state, &relays, &created, &created["turn"])["turn"], us);
    for turn in joins(&mut state, &relays, &created) {
        assert_of(&turn, us);
    }
}

#[test]
fn with_no_relay_no_answer_holds_a_credential() {
    let none = Relays(Vec::new());
    let mut state = MasterState::new();
    let (created, said) = captured::run(|| create(&mut state, &none, json!({"relay_ms": {"eu": 1}})));
    assert_eq!(created["turn"], json!({}));
    assert!(!said.iter().any(|l| l.contains("relay=")), "{said:?}");
    assert_eq!(state.lobbies[created["sessionId"].as_str().unwrap()].relay, None);
    for turn in joins(&mut state, &none, &created) {
        assert_eq!(turn, json!({}));
    }
}

#[test]
fn a_direct_lobby_has_no_relay() {
    let relays = two_relays();
    let mut state = MasterState::new();
    let created = create(&mut state, &relays, json!({"conn": "direct", "direct_port": 7777}));
    assert!(created.get("turn").is_none());
    assert_eq!(state.lobbies[created["sessionId"].as_str().unwrap()].relay, None);
}

#[test]
fn the_challenge_lists_the_relays_only_when_there_is_a_choice() {
    let mut state = MasterState::new();
    let mut ask = |relays: &Relays| h_challenge(&mut state, relays, Instant::now(), HOST).1;
    let listed = ask(&two_relays());
    assert_eq!(listed["relays"], json!([{"id": "us", "addr": "192.0.2.1:3478"}, {"id": "eu", "addr": "192.0.2.2:3479"}]));
    assert!(!listed.to_string().contains("secret"), "a secret left the master: {listed}");
    let one = Relays(two_relays().0.into_iter().take(1).collect());
    for relays in [one, Relays(Vec::new())] {
        let answer = ask(&relays);
        assert!(answer.get("relays").is_none() && answer["nonce"].is_string(), "{answer}");
    }
}
