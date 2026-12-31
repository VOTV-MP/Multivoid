//! `/v1/join` by lobby id, and what a join answers for a row already found (by id here, by code in
//! `join_code`).

use super::{as_str, rate_ok, reach_probe, Lobby, MasterState, RL_JOIN};
use crate::common::{ip_bucket, log};
use crate::ice::{ice_block, Relays, TURN_TTL_JOIN};
use serde_json::{json, Value};

pub fn h_join(state: &mut MasterState, relays: &Relays, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "join", RL_JOIN.0, RL_JOIN.1) {
        return (429, json!({"error": "rate"}));
    }
    let pub_id = match as_str(body, "lobbyId") {
        Some(s) => s.to_string(),
        None => return (400, json!({"error": "lobbyId required"})),
    };
    // A hidden row is answered exactly as an id nobody holds, through the same return: the public id of
    // a lobby whose host chose not to be listed is a capability the host handed out itself (a code, an
    // address), and the master must not confirm one it was merely guessed or scraped at.
    let found = state.lobby_by_public.get(&pub_id).and_then(|sid| state.lobbies.get(sid)).filter(|lo| lo.listed);
    let Some(lo) = found else {
        return (404, json!({"error": "lobby not found"}));
    };
    join_answer(lo, relays, ip)
}

/// What a join answers for a row it found, by id or by code: a Direct row's address, a Brokered row's
/// signaling details and credentials. Whether the row may be joined is the caller's to decide.
pub fn join_answer(lo: &Lobby, relays: &Relays, ip: &str) -> (u16, Value) {
    // lo.locked is a browser UI hint, and THE GATE BEHIND IT NOW EXISTS (2026-08-31, game
    // proto 149): a joiner proves knowledge of the lobby password inside the peer-admission
    // exchange and a wrong or missing proof is refused before a seat is spent. The master
    // does not participate -- it echoes a bool a host asserted and verifies nothing, which
    // is correct: the gate belongs at the host's own admission, not at the listing.
    //
    // THIS COMMENT HAS NOW BEEN WRONG IN BOTH DIRECTIONS. It first claimed a "game-layer
    // post-Connected join-secret challenge" that existed nowhere; the correction ("NO
    // admission gate behind it: a locked lobby is enterable by anyone") was true for six
    // weeks and went stale the day the gate shipped, and it was STILL LIVE ON THE DEPLOYED
    // MASTER when an audit read it. A status sentence is a claim about code that moves --
    // in a file that only changes when someone remembers it exists.
    if lo.conn == "direct" && lo.direct_port != 0 {
        log(&format!(
            "join {} DIRECT -> {}:{} from {}",
            lo.lobby_id, lo.ip, lo.direct_port, ip
        ));
        // `hostIdentity` RIDES THE DIRECT RESPONSE TOO (2026-08-31). It used to be P2P-only,
        // because on that lane it is the ROUTING name -- what signaling rendezvouses on --
        // and a direct joiner dials an address instead. Since the peer-identity work it is
        // ALSO the value a joiner binds the answering key to, and a password proof refuses
        // to be emitted without that binding. So a LOCKED + DIRECT lobby was unjoinable
        // from the browser: the client had nothing to bind to and closed itself.
        //
        // The client already caps and parses this field on the P2P branch; adding it here
        // costs one clone of a value this function already holds.
        return (200, json!({
            "conn": "direct",
            "addr": reach_probe::dial_string(&lo.ip, lo.direct_port),
            "hostIdentity": lo.host_identity.clone()
        }));
    }
    let session_id = lo.session_id.clone();
    let host_identity = lo.host_identity.clone();
    let lobby_id = lo.lobby_id.clone();
    // No `peerIdentity`. The master used to mint a `c<16hex>` here for the joiner
    // to install with ResetIdentity; a joiner has registered under its OWN durable
    // key since b144 and stopped reading this field then, and the relay now
    // registers only keys their holder signed for -- so a minted name is one no
    // peer could use even if it wanted to. Retired with the b<=133 cohort.
    log(&format!("join {lobby_id} from {ip}"));
    let mut resp = serde_json::Map::new();
    resp.insert("sessionId".into(), json!(session_id));
    resp.insert("hostIdentity".into(), json!(host_identity));
    resp.insert("conn".into(), json!("p2p"));
    // TURN cred bound to the joiner's IP bucket (audit M2), not the fresh peer id.
    resp.extend(ice_block(relays.get(lo.relay), &ip_bucket(ip), TURN_TTL_JOIN));
    (200, Value::Object(resp))
}
