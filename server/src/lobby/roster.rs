//! The facts a host tells the master beyond the session, and the two routes that serve them: a lobby's
//! day, mode, custom-content flag, cheats switch and description, and its players (nick, seconds in the game,
//! which is the host). The row of the list carries the numbers; `POST /v1/lobby` serves one lobby's names on a pick;
//! `POST /v1/find` answers which lobbies hold a player whose name contains a text.
//!
//! Every field is the host's own claim, bounded here and verified by nobody. Nicks live in memory only: each
//! beat replaces the list, and the lobby's expiry takes it. No log line names a nick, a query or a description.

use super::{
    as_bool, as_int, as_str, listed_lobbies, rate_ok, Lobby, MasterState, FIND_ALL_KEY, RL_FIND, RL_FIND_ALL,
    RL_LOBBY,
};
use crate::common::{clamp_bytes, clamp_str};
use serde_json::{json, Value};
use std::time::{Duration, Instant};

/// `Lobby::mode` of a host that sent none.
pub const MODE_UNSENT: u8 = 255;
const MODE_MAX: i64 = 7; // the game's mode enum has eight members (ue_wrap game_mode)
const DAY_MAX: i64 = 100_000;
const NICK_CHARS: usize = 20; // the client's nick cap (player_handshake.h)
const NICK_BYTES: usize = 80; // 20 code points of at most 4 bytes
const DESC_CHARS: usize = 240;
const DESC_BYTES: usize = 240;
const SECONDS_MAX: i64 = 2_678_400; // 31 days
const DESC_WINDOW: Duration = Duration::from_secs(60);
const FIND_MIN_CHARS: usize = 3;
const FIND_MAX_CHARS: usize = 20;
const FIND_HITS: usize = 20;

/// One player a host listed.
pub struct Player {
    pub nick: String,
    pub folded: String, // `fold(nick)`: what a find compares
    pub joined: Instant,
    pub host: bool,
}

/// The one case rule of the name search: a simple 1:1 lowercase, `c.to_lowercase()` when it yields exactly
/// one char, else `c`. The master folds the stored nick and the query alike, so the master alone decides what
/// matches. The client has its own table (`coop/text/case_fold`, generated from the Unicode data) for the
/// local name filter, which must agree with the game's own text; this one serves a search no client runs,
/// and sharing the table would tie a master redeploy to a mod release.
pub fn fold(s: &str) -> String {
    s.chars()
        .map(|c| {
            let mut lower = c.to_lowercase();
            match (lower.next(), lower.next()) {
                (Some(one), None) => one,
                _ => c,
            }
        })
        .collect()
}

/// A description as stored: a line break or a tab is a space (`clamp_str` would drop it and glue the
/// words), then cut to 240 chars and to 240 bytes.
fn clean_desc(raw: &str) -> String {
    let spaced: String = raw.chars().map(|c| if matches!(c, '\n' | '\r' | '\t') { ' ' } else { c }).collect();
    clamp_bytes(&clamp_str(&spaced, DESC_CHARS), DESC_BYTES)
}

/// The players of a beat: at most `cap` kept, a non-object or a nameless guest skipped (the host is kept with
/// an empty nick), `h` kept for the first entry that carries it. `s` (seconds in the game) becomes a join
/// instant against the injected clock.
fn parse_players(list: &[Value], cap: i64, now: Instant) -> Vec<Player> {
    let cap = cap.max(0) as usize;
    let mut out: Vec<Player> = Vec::new();
    let mut host_seen = false;
    for entry in list {
        if out.len() >= cap {
            break;
        }
        if !entry.is_object() {
            continue;
        }
        let nick = clamp_bytes(&clamp_str(as_str(entry, "n").unwrap_or(""), NICK_CHARS), NICK_BYTES);
        let host = !host_seen && as_bool(entry, "h", false);
        // A guest with no name has nothing to list. The host stays, nameless: its row is the lobby's own name
        // on the client until a beat carries its nick.
        if nick.trim().is_empty() && !host {
            continue;
        }
        let secs = as_int(entry, "s", 0).clamp(0, SECONDS_MAX) as u64;
        let joined = now.checked_sub(Duration::from_secs(secs)).unwrap_or(now);
        host_seen |= host;
        out.push(Player { folded: fold(&nick), nick, joined, host });
    }
    out
}

/// Take a create's or a beat's facts into the lobby. A field that is absent or malformed is skipped and never
/// fails the call; the one exception is `names`, which fails CLOSED: only an explicit `true` shows names.
/// A password-locked lobby shows none whatever its host sends.
pub fn apply_facts(lo: &mut Lobby, body: &Value, now: Instant) {
    // The day is the one the game's own screens show (the save's Z + 1), so a host that read it sends 1 or more
    // and 0 means "not sent": a value below 1, absent or malformed, claims nothing and keeps what is stored.
    let day = as_int(body, "day", 0);
    if day >= 1 {
        lo.day = day.min(DAY_MAX) as i32;
    }
    let mode = as_int(body, "mode", lo.mode as i64);
    lo.mode = if (0..=MODE_MAX).contains(&mode) { mode as u8 } else { MODE_UNSENT };
    // Read as a JSON bool and nothing else: a string or a number is no answer, and `as_bool`'s truthiness
    // would turn the text "false" into true.
    if let Some(Value::Bool(custom)) = body.get("custom") {
        lo.custom = Some(*custom);
    }
    if let Some(Value::Bool(cheats)) = body.get("cheats") {
        lo.cheats = Some(*cheats);
    }

    let names = body.get("names");
    if matches!(names, Some(Value::Bool(true))) && !lo.locked {
        lo.names_hidden = false;
        if let Some(list) = body.get("players").and_then(Value::as_array) {
            lo.players = Some(parse_players(list, lo.players_max, now));
        }
    } else {
        lo.names_hidden = true;
        // A host that says anything about names has spoken, so its stored list is emptied; an old host (no
        // `names`, never a list) stays "never sent".
        if names.is_some() || lo.players.is_some() {
            lo.players = Some(Vec::new());
        }
    }

    // The description is on every beat; a change is taken once a minute, so a beat that carries a refused
    // one is followed by a beat that carries it again and the master takes it then.
    if let Some(raw) = as_str(body, "desc") {
        let desc = clean_desc(raw);
        let due = lo.desc_at.map_or(true, |at| now.saturating_duration_since(at) >= DESC_WINDOW);
        if desc != lo.desc && due {
            lo.desc = desc;
            lo.desc_at = Some(now);
        }
    }
}

/// `POST /v1/lobby` `{"id": "<lobbyId>"}`: one listed lobby's players and description.
///
/// MTA's master list carries no player names: its client queries the picked server itself for them
/// (Client/core/ServerBrowser/CServerInfo.cpp:507, answered by the game server's own reply, Server/mods/
/// deathmatch/logic/ASE.cpp:491-509). Ours asks the MASTER on a pick, because an Automatic (P2P) host has
/// no address a browser could dial, so the host's beat is the only place its players are told.
pub fn h_lobby(state: &mut MasterState, now: Instant, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "lobby", RL_LOBBY.0, RL_LOBBY.1) {
        return (429, json!({"error": "rate"}));
    }
    let Some(id) = as_str(body, "id") else {
        return (400, json!({"error": "id required"}));
    };
    let Some(lo) = listed_lobbies(state).find(|lo| lo.lobby_id == id) else {
        return (404, json!({"error": "unknown_lobby"}));
    };
    let hidden = lo.names_hidden || lo.locked;
    let players: Vec<Value> = match (&lo.players, hidden) {
        (Some(list), false) => list
            .iter()
            .map(|p| {
                let mut entry = json!({"n": p.nick, "s": now.saturating_duration_since(p.joined).as_secs()});
                if p.host {
                    entry["h"] = json!(true);
                }
                entry
            })
            .collect(),
        _ => Vec::new(),
    };
    (200, json!({"names_known": lo.players.is_some(), "names_hidden": hidden, "desc": lo.desc, "players": players}))
}

/// `POST /v1/find` `{"nick": "<text>"}`: the listed lobbies that hold a player whose name contains the text.
///
/// MTA keeps no central name index: its browser has a Players search (Client/core/ServerBrowser/
/// CServerBrowser.cpp:226, `SearchTypes::PLAYERS`), but it runs client-side over the servers the client
/// itself queried. Ours cannot query a host that has no dialable address, so the master, which already holds
/// the names of every listed host that allows it, answers; this route is ours. The host's `names` switch is
/// its answer to who may be found. Names-hidden lobbies are skipped whole. The reply names ids only: no
/// address, no nick, no count.
///
/// Two budgets: the address's own class, and one for the whole master (`RL_FIND_ALL`). A find scans every
/// lobby under the state's one lock and is cached nowhere, so many addresses together must not be able to
/// hold that lock. The address class is asked first: a refused address spends nothing of the master's.
pub fn h_find(state: &mut MasterState, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "find", RL_FIND.0, RL_FIND.1) {
        return (429, json!({"error": "rate"}));
    }
    if !state.rate.hit(FIND_ALL_KEY, Instant::now(), RL_FIND_ALL.0, RL_FIND_ALL.1) {
        return (429, json!({"error": "rate"}));
    }
    let stripped = clamp_str(as_str(body, "nick").unwrap_or(""), FIND_MAX_CHARS);
    let query = fold(stripped.trim());
    let chars = query.chars().count();
    if !(FIND_MIN_CHARS..=FIND_MAX_CHARS).contains(&chars) {
        return (400, json!({"error": "bad_query"}));
    }
    let mut hits: Vec<&Lobby> = listed_lobbies(state)
        .filter(|lo| !lo.names_hidden && !lo.locked)
        .filter(|lo| lo.players.as_ref().is_some_and(|list| list.iter().any(|p| p.folded.contains(&query))))
        .collect();
    // The list's own order is a HashMap's; the hits are ordered here so a search reads the same twice:
    // proved hosts first, then the lobby's folded name, then its id.
    hits.sort_by_cached_key(|lo| (!lo.proved, fold(&lo.name), lo.lobby_id.clone()));
    let more = hits.len() > FIND_HITS;
    let ids: Vec<&str> = hits.iter().take(FIND_HITS).map(|lo| lo.lobby_id.as_str()).collect();
    (200, json!({"ids": ids, "more": more}))
}
