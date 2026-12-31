//! The create domain: `/v1/host/challenge` and `/v1/host`, the handlers that list a lobby, and the
//! row-table helpers they alone use (replace by key, the per-address count, the eviction).

use super::join_code;
use super::reach::{self, CheckState};
use super::roster::apply_facts;
use super::{
    as_bool, as_int, as_str, build_claim_from_body, clamp_field, drop_lobby, host_listed, rate_ok, Lobby,
    MasterState, MAX_GAME, MAX_GAME_BUILD, MAX_LOBBIES_GLOBAL, MAX_LOBBIES_PER_IP, MAX_NAME, MAX_PLAYERS, MAX_VERSION,
    MAX_WORLD, RL_CHALLENGE, RL_CREATE,
};
use crate::common::{identity_shape_ok, ip_bucket, log};
use crate::ice::{ice_block, pick_relay, pick_words, HostTurn, Relays, HOST_TURN_RENEW_AFTER, TURN_TTL_HOST};
use crate::lobby_proof::judge;
use crate::master_config::CFG;
use crate::version_gate::{below_floor, version_gate_env};
use serde_json::{json, Value};
use std::net::IpAddr;
use std::time::{Duration, Instant};

/// Make room for one more row: while the table is full, drop a row the master has not reached first, then
/// the stalest UNPROVED row, and only when every row is proved the stalest proved one. A proved create is
/// never refused at the cap; an unproved one is, before this runs, when every row is proved. The reached rank
/// leads so that junk that passes no check cannot push out a host the master has seen answer. MTA caps
/// nothing: each client queries the port of every row it lists itself
/// (Client/core/ServerBrowser/CServerList.cpp:490-595), so a bogus row costs a viewer a probe and the master
/// nothing (its own side is not in the reference tree); a master that takes pushes needs a cap, and the
/// check and the proof rank who leaves first.
pub fn evict_if_full(state: &mut MasterState) {
    while state.lobbies.len() >= MAX_LOBBIES_GLOBAL {
        let victim = state
            .lobbies
            .values()
            .min_by_key(|lo| (lo.reached, lo.proved, lo.last_seen))
            .map(|lo| (lo.session_id.clone(), lo.lobby_id.clone(), lo.proved));
        match victim {
            Some((sid, pub_id, proved)) => {
                drop_lobby(state, &sid, &pub_id);
                let tier = if proved { "proved" } else { "unproved" };
                log(&format!("evicted stalest {tier} lobby {pub_id} (global cap)"));
            }
            None => break,
        }
    }
}

/// The (session, lobby) ids of every row that lists `identity`.
fn rows_of_key(state: &MasterState, identity: &str) -> Vec<(String, String)> {
    let rows = state.lobbies.values().filter(|lo| lo.host_identity == identity);
    rows.map(|lo| (lo.session_id.clone(), lo.lobby_id.clone())).collect()
}

/// The (session, lobby) ids of every Direct row at the address and port `lo` names.
fn rows_at_endpoint(state: &MasterState, lo: &Lobby) -> Vec<(String, String)> {
    if lo.conn != "direct" {
        return Vec::new();
    }
    let rows = state.lobbies.values().filter(|row| reach::same_endpoint(row, lo));
    rows.map(|row| (row.session_id.clone(), row.lobby_id.clone())).collect()
}

pub fn lobbies_per_ip(state: &MasterState, ip: &str) -> usize {
    // Count by the coarse bucket (audit M3), not the exact address, so an IPv6 /64
    // can't mint MAX_LOBBIES_PER_IP lobbies per /128.
    let bucket = ip_bucket(ip);
    state.lobbies.values().filter(|lo| ip_bucket(&lo.ip) == bucket).count()
}

/// `POST /v1/host/challenge`: the nonce a create signs. Counted in its own rate class, bound to
/// the caller's address bucket, single use, alive 30 s. Issuing stores nothing (see
/// `lobby_proof::Nonces`), so no flood of challenges can fill a table; the rate class cannot
/// refuse an honest host either (`rate_table`). MTA's announce has no challenge
/// (CMasterServerAnnouncer.h:235-267) and its server-side one is answered, not issued
/// (CHTTPD.cpp:131-170): here the master issues it because it is the party that must be convinced.
///
/// With two relays or more the answer also lists them (`relays`, ids and addresses): the host measures
/// each before its create.
pub fn h_challenge(state: &mut MasterState, relays: &Relays, now: Instant, ip: &str) -> (u16, Value) {
    if !rate_ok(state, ip, "challenge", RL_CHALLENGE.0, RL_CHALLENGE.1) {
        return (429, json!({"error": "rate"}));
    }
    let mut answer = json!({"nonce": state.nonces.issue(&ip_bucket(ip), now)});
    if let Some(list) = relays.announced() {
        answer["relays"] = list;
    }
    (200, answer)
}

/// What the handlers read from outside the request: the clock, this master's names, the floor, the block list,
/// the TCP peer the request arrived from, the join codes' secret and miss budget, and the TURN relays.
pub struct HostCtx<'a> {
    pub now: Instant,
    pub names: &'a [String],
    pub min_listed_proto: i64,
    /// The operator's block list (`COOP_BLOCKED_IDENTITIES`): identities no create may list.
    pub blocked: &'a [String],
    /// The socket peer, not the address resolved from a proxy header: the one address a request proves.
    pub peer: IpAddr,
    /// `COOP_CODE_SECRET`: the key a join code's tag is signed and checked with (`join_code`).
    pub code_secret: &'a [u8],
    /// `COOP_JOIN_CODE_MISS_PER_MIN`: the master-wide budget of codes that match no lobby.
    pub code_miss_per_min: usize,
    /// `COOP_TURN_RELAYS`: the relays a lobby is given one of.
    pub relays: &'a Relays,
    /// The age at which a beat mints a host's TURN credential anew.
    pub turn_renew_after: Duration,
}

impl HostCtx<'static> {
    pub fn live(peer: IpAddr) -> HostCtx<'static> {
        HostCtx {
            now: Instant::now(),
            names: &CFG.public_names,
            min_listed_proto: CFG.min_listed_proto,
            blocked: &CFG.blocked_identities,
            peer,
            code_secret: &CFG.code_secret,
            code_miss_per_min: CFG.join_code_miss_per_min,
            relays: Relays::live(),
            turn_renew_after: HOST_TURN_RENEW_AFTER,
        }
    }
}

/// The code secret a test context signs with.
#[cfg(test)]
pub const TEST_CODE_SECRET: [u8; 32] = [0x5c; 32];

/// The relay list a test context holds unless it sets its own: none.
#[cfg(test)]
pub const NO_RELAYS: &Relays = &Relays(Vec::new());

#[cfg(test)]
impl<'a> HostCtx<'a> {
    /// A context for a test: the peer is a documentation address, so a test's own `ip` argument reads as
    /// one that came from a header unless it sets `peer` to match.
    pub fn test(now: Instant, names: &'a [String], min_listed_proto: i64, blocked: &'a [String]) -> HostCtx<'a> {
        HostCtx {
            now,
            names,
            min_listed_proto,
            blocked,
            peer: IpAddr::from([192, 0, 2, 1]),
            code_secret: &TEST_CODE_SECRET,
            code_miss_per_min: crate::master_config::JOIN_CODE_MISS_PER_MIN_DEFAULT as usize,
            relays: NO_RELAYS,
            turn_renew_after: HOST_TURN_RENEW_AFTER,
        }
    }
}

/// `POST /v1/host`. Refusals run in this order: shape, block list, nonce, proof, floor, caps, then the eviction.
pub fn h_host(state: &mut MasterState, ctx: &HostCtx, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "create", RL_CREATE.0, RL_CREATE.1) {
        return (429, json!({"error": "rate"}));
    }

    let mut lo = Lobby::draft(ip);
    let name = clamp_field(body, "name", MAX_NAME);
    lo.name = if name.is_empty() { "VOTV Coop".into() } else { name };
    // v122 Paper-pair identity: game + proto. `version` is the LEGACY pre-v122
    // display tag (old hosts sent their game version here) -- pass-through, no
    // fabricated default.
    lo.version = clamp_field(body, "version", MAX_VERSION);
    lo.game = clamp_field(body, "game", MAX_GAME);
    lo.game_build = clamp_field(body, "game_build", MAX_GAME_BUILD);
    lo.proto = as_int(body, "proto", 0).clamp(0, 65535);
    // Version-pair gate (2026-08-29): shape-invalid game / impossible build
    // numbers are refused BEFORE the lobby exists -- see version_gate.rs.
    if let Err(reason) = version_gate_env(&lo.game, lo.proto, &lo.game_build) {
        log(&format!("host REFUSED from {}: {} (name='{}')", ip, reason, lo.name));
        return (400, json!({"error": reason}));
    }
    // The identity joiners dial: the host's own durable public key, `gen:<64 hex>`.
    // REQUIRED since 2026-08-29. It used to be optional, with a minted `h<16hex>`
    // fallback for an already-released host that sent none -- that fallback is
    // retired with the b<=133 cohort (user decision), and its retirement is not
    // cosmetic: a minted name is one the master ASSERTS on a host's behalf, and
    // the signaling relay now registers nothing that its holder did not sign for.
    // Advertising a name no peer can be registered under would list a lobby that
    // is unjoinable, which is the exact failure this endpoint exists to prevent.
    //
    // A pre-b145 host therefore gets a 400 here and never reaches the relay, so
    // its deprecation is a NAMED refusal at the first call rather than a silent
    // rendezvous failure two hops later.
    match as_str(body, "identity") {
        Some(id) if identity_shape_ok(id) => lo.host_identity = id.to_string(),
        _ => {
            log(&format!("host REFUSED from {}: missing/bad identity", ip));
            return (400, json!({"error": "this build is too old to host -- update Multivoid"}));
        }
    }
    lo.world = clamp_field(body, "world", MAX_WORLD);
    lo.locked = as_bool(body, "locked", false);
    lo.players_max = as_int(body, "players_max", 4).clamp(1, MAX_PLAYERS);
    apply_facts(&mut lo, body, ctx.now);
    (lo.build_sha, lo.build_key, lo.build_sig) = build_claim_from_body(body);
    lo.listed = host_listed(body);

    if as_str(body, "conn") == Some("direct") {
        let dp = as_int(body, "direct_port", -1);
        if !(1024..=65535).contains(&dp) {
            // REJECT loudly BEFORE registering (audit R1): a silent p2p downgrade
            // would hand joiners ICE creds a LanDirect host can't speak.
            return (400, json!({"error": "direct_port out of range (1024-65535)"}));
        }
        lo.conn = "direct".into();
        lo.direct_port = dp;
    }
    lo.players_cur = 1;
    lo.last_seen = ctx.now;
    lo.created_at = ctx.now;
    lo.peer_ip = ctx.peer;
    lo.ip_from_header = reach::from_header(ip, ctx.peer);

    // The proof. A nonce is spent here, so every shape refusal above leaves it alive.
    match judge(&mut state.nonces, ctx.names, &ip_bucket(ip), ctx.now, body, &lo.host_identity, lo.proto) {
        Ok(proved) => lo.proved = proved,
        Err(why) => {
            let (status, error) = why.answer();
            log(&format!("host REFUSED from {ip}: {error} (b{})", lo.proto));
            return (status, json!({"error": error}));
        }
    }
    if below_floor(lo.proto, ctx.min_listed_proto) {
        log(&format!("host REFUSED from {ip}: b{} is below the listed floor {}", lo.proto, ctx.min_listed_proto));
        return (403, json!({"error": "build-too-old"}));
    }
    // The operator's block (MTA's master flags a row RESTRICTION_BLOCK_SERVER and every client hides
    // it, Client/core/ServerBrowser/CServerList.h:75 and CServerBrowser.cpp:1358). Asked after the
    // proof and the floor: a build that must prove learns its key is blocked only by proving it, so
    // an unauthenticated create cannot probe the list. A create of an older build, which need not
    // prove, proves nothing and so may learn it; it is refused here all the same. A proved blocked
    // create has spent its nonce, as any proved create does.
    if ctx.blocked.contains(&lo.host_identity) {
        log(&format!("host REFUSED from {ip}: blocked identity (b{})", lo.proto));
        return (403, json!({"error": "blocked"}));
    }

    // One row per proved key and one Direct row per address and port: the caps count the rows they replace as
    // gone; nothing drops until they pass. MTA's identity of a row is address and port
    // (CServerList.cpp:700-706); a P2P host has no stable address a joiner could dial, so its key is the
    // identity and a restarted host keeps one row. A Direct create naming a taken address and port replaces
    // that row whatever its tier or key: the newer create wins, since a refusal would end the host's
    // announcing for its whole hosting. The new row keeps `reached` only when it is the same host at the same
    // place (same key, same address, same port): a different key starts unreached.
    let by_key = if lo.proved { rows_of_key(state, &lo.host_identity) } else { Vec::new() };
    // The code the key's own row holds now, read before that row goes: it is what a same-key create keeps.
    let kept_code = by_key.first().and_then(|(sid, _)| state.lobbies.get(sid)).map(|row| row.code.clone());
    let mut replaced = by_key.clone();
    replaced.extend(rows_at_endpoint(state, &lo).into_iter().filter(|row| !by_key.contains(row)));
    let same_host_there = |sid: &String| {
        state.lobbies.get(sid).is_some_and(|row| {
            row.reached && row.host_identity == lo.host_identity && reach::same_endpoint(row, &lo)
        })
    };
    let inherits_reached = (lo.conn == "direct" || lo.proved) && replaced.iter().any(|(sid, _)| same_host_there(sid));
    let mine = |sid: &String| state.lobbies.get(sid).is_some_and(|row| ip_bucket(&row.ip) == ip_bucket(ip));
    if lobbies_per_ip(state, ip) - replaced.iter().filter(|(sid, _)| mine(sid)).count() >= MAX_LOBBIES_PER_IP {
        return (429, json!({"error": "too many lobbies for this address"}));
    }
    // A table of nothing but proved rows is not made room in by an unproved create: that would
    // let unproved junk churn real hosts out. A proved create always gets a place.
    if !lo.proved && state.lobbies.len() >= MAX_LOBBIES_GLOBAL && state.lobbies.values().all(|row| row.proved) {
        log(&format!("host REFUSED from {ip}: b{} unproved, every row is proved and the table is full", lo.proto));
        return (429, json!({"error": "the master is full of proved lobbies"}));
    }
    lo.draw_ids();
    if let Some((_, public_id)) = by_key.first() {
        lo.lobby_id = public_id.clone(); // the row keeps its public id; session and token are re-issued
    }
    for (sid, public_id) in &replaced {
        drop_lobby(state, sid, public_id);
    }
    // After the replaced rows' codes are free, so the same key may reclaim its own.
    lo.code = join_code::choose(state, ctx.code_secret, &lo, kept_code, body);
    lo.generation = state.next_generation();
    lo.reached = inherits_reached;
    lo.check = CheckState::at_create(&lo, body, ctx.now);
    let told = reach::word(&lo);
    let (relay_ms, relay_wish) = (body.get("relay_ms"), as_str(body, "relay_wish"));
    // A DIRECT host never touches ICE, so it has no relay.
    lo.relay = if lo.conn == "direct" { None } else { pick_relay(ctx.relays, relay_ms, relay_wish) };
    let relay = lo.relay;

    let session_id = lo.session_id.clone();
    let lobby_id = lo.lobby_id.clone();
    let host_identity = lo.host_identity.clone();
    let token = lo.token.clone();
    let conn = lo.conn.clone();
    let is_direct = conn == "direct";
    let (code, code_tag) = join_code::told(ctx.code_secret, &lo.code, &host_identity);

    // Room is made only for a create that passed every check above: a refused one must cost
    // nobody else their lobby.
    evict_if_full(state);
    let said = format!("host {lobby_id} '{}' game={} ({}) b{}", lo.name, lo.game, lo.game_build, lo.proto);
    let said = format!("{said} {} from {ip}", if lo.proved { "proved" } else { "unproved" });
    state.lobby_by_public.insert(lobby_id.clone(), session_id.clone());
    state.code_index.insert(code.clone(), session_id.clone());
    state.lobbies.insert(session_id.clone(), lo);
    log(&format!("{said} ({} live)", state.lobbies.len()));
    if let Some(picked) = relay {
        log(&format!("host {lobby_id} {}", pick_words(ctx.relays, picked, relay_ms, relay_wish)));
    }

    let mut resp = serde_json::Map::new();
    resp.insert("sessionId".into(), json!(session_id));
    resp.insert("lobbyId".into(), json!(lobby_id));
    resp.insert("hostIdentity".into(), json!(host_identity));
    resp.insert("token".into(), json!(token));
    resp.insert("conn".into(), json!(conn));
    resp.insert("reach".into(), json!(told));
    resp.insert("code".into(), json!(code));
    resp.insert("codeTag".into(), json!(code_tag));
    // A DIRECT host never touches signaling/ICE -> no creds. P2P hosts get the block.
    // TURN cred is bound to the client's IP bucket (audit M2), not the host identity.
    if !is_direct {
        let block = ice_block(ctx.relays.get(relay), &ip_bucket(ip), TURN_TTL_HOST);
        if let (Some(turn), Some(lo)) = (block.get("turn"), state.lobbies.get_mut(&session_id)) {
            lo.turn = HostTurn::minted_now(turn, Instant::now());
        }
        resp.extend(block);
    }
    (200, Value::Object(resp))
}
