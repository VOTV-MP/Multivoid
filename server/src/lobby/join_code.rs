//! Join codes: a short secret a host hands to friends so they can join a game the list does not show.
//!
//! Every row gets one at its create, drawn from the OS CSPRNG (8 characters of a 32-letter alphabet, 2^40
//! codes), unique among the live rows. The code is given to the host alone, in the create answer, and is
//! absent from every route a stranger reads. It follows the host's proved KEY, as the public lobby id does:
//! a same-key create keeps it, and a master restart does not lose it, because the answer also carries a tag
//! (HMAC-SHA256 under `COOP_CODE_SECRET` over the code and the host's key) that the host sends back with its
//! next create. A create that carries a code with a tag that does not verify for ITS key, or a code another
//! row holds, is given a fresh one in the same answer shape, so a guess is never told from a taken code.
//!
//! `/v1/join {code}` answers as a join by id does, and also for a hidden row: a code is a hidden row's only
//! door. Its two budgets are spent apart from `/v1/join`'s own: an address's `join_code` class counts every
//! request, and a master-wide budget counts only the codes that matched nothing, so a streamer's viewers
//! joining by one live code never spend it while a scan of the code space does. No log line carries any
//! character of a code; misses are a counter the sweeper prints.
//!
//! MTA has no such code: its servers are found by address and port. A game with no address to give, and a
//! hidden one, are joined by this token alone, which is why it is ours.

use super::host::HostCtx;
use super::{as_str, auth_by_session, body_has, h_join, join_answer, rate_ok, Lobby, MasterState, RL_MUTATE};
use crate::common::{hex_to_bytes, log};
use ring::hmac;
use serde_json::{json, Value};
use std::time::Duration;

/// The characters a code is drawn from: no 0, 1, I or O. A power of two, so a random byte masked to five
/// bits is uniform over it.
pub const ALPHABET: &[u8; 32] = b"23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
pub const CODE_LEN: usize = 8;
/// Where a typed code may carry its one dash (`XXXX-XXXX`).
const DASH_AT: usize = 4;

/// An address's `/v1/join` by code: every request counts, hit or miss.
pub const RL_JOIN_CODE: (Duration, usize) = (Duration::from_secs(60), 10);
/// The master-wide budget of codes that matched no lobby. The key cannot collide with an address bucket: a
/// bucket is never `*`.
pub const MISS_KEY: &str = "*|join_code_miss";
pub const MISS_WINDOW: Duration = Duration::from_secs(60);

/// A fresh code that no live row holds.
pub fn draw(state: &MasterState) -> String {
    loop {
        let mut raw = [0u8; CODE_LEN];
        getrandom::getrandom(&mut raw).expect("OS CSPRNG unavailable");
        let code: String = raw.iter().map(|b| ALPHABET[(b & 31) as usize] as char).collect();
        if !state.code_index.contains_key(&code) {
            return code;
        }
    }
}

fn mac_input(code: &str, identity: &str) -> Vec<u8> {
    let mut msg = Vec::with_capacity(code.len() + identity.len());
    msg.extend_from_slice(code.as_bytes());
    msg.extend_from_slice(identity.as_bytes());
    msg
}

/// The tag a host keeps with its code: 64 lowercase hex characters.
pub fn tag(secret: &[u8], code: &str, identity: &str) -> String {
    let key = hmac::Key::new(hmac::HMAC_SHA256, secret);
    hmac::sign(&key, &mac_input(code, identity)).as_ref().iter().map(|b| format!("{b:02x}")).collect()
}

/// Whether `tag_hex` is the tag of `code` for `identity` under `secret`. Compared by `ring`, in constant time.
pub fn tag_ok(secret: &[u8], code: &str, identity: &str, tag_hex: &str) -> bool {
    let Some(raw) = hex_to_bytes::<32>(tag_hex) else { return false };
    let key = hmac::Key::new(hmac::HMAC_SHA256, secret);
    hmac::verify(&key, &mac_input(code, identity), &raw).is_ok()
}

/// Whether `s` is a code exactly as the master issues one: eight characters of the alphabet.
fn is_plain_code(s: &str) -> bool {
    s.len() == CODE_LEN && s.bytes().all(|b| ALPHABET.contains(&b))
}

/// A typed code as the master reads it: ASCII upper case, one dash after the fourth character removed, then
/// eight characters of the alphabet. Uppercasing is ASCII only, so a look-alike from another script is
/// refused and never mapped.
pub fn normalize(typed: &str) -> Option<String> {
    if typed.len() > CODE_LEN + 1 {
        return None;
    }
    let mut code = typed.to_ascii_uppercase();
    if code.len() == CODE_LEN + 1 && code.as_bytes()[DASH_AT] == b'-' {
        code.remove(DASH_AT);
    }
    is_plain_code(&code).then_some(code)
}

/// The code a new row takes. The row's own, when this create replaces a row of the same proved key (read
/// before it was dropped, so a renewed code is the one that lives); else the one the host carried, when its
/// tag verifies for this proved key and no other row holds it; else a fresh one.
pub fn choose(state: &MasterState, secret: &[u8], lo: &Lobby, kept: Option<String>, body: &Value) -> String {
    let free = |code: &str| !code.is_empty() && !state.code_index.contains_key(code);
    if let Some(code) = kept.filter(|c| free(c)) {
        return code;
    }
    if lo.proved {
        if let (Some(code), Some(tag_hex)) = (as_str(body, "code"), as_str(body, "codeTag")) {
            if is_plain_code(code) && free(code) && tag_ok(secret, code, &lo.host_identity, tag_hex) {
                return code.to_string();
            }
        }
    }
    draw(state)
}

/// The create answer's and the renewal's two fields.
pub fn told(secret: &[u8], code: &str, identity: &str) -> (String, String) {
    (code.to_string(), tag(secret, code, identity))
}

/// `POST /v1/join`: by `lobbyId` (`h_join`) or by `code`. A body that names a code takes the code's route
/// and its classes alone, never `join`'s.
pub fn route_join(state: &mut MasterState, ctx: &HostCtx, ip: &str, body: &Value) -> (u16, Value) {
    if body_has(body, "code") {
        h_join_code(state, ctx, ip, body)
    } else {
        h_join(state, ctx.relays, ip, body)
    }
}

/// The order is `h_find`'s: the address's own class first (every request, hit or miss), then the master's
/// miss budget asked without spending it, then the lookup; the budget is spent only by a miss.
pub fn h_join_code(state: &mut MasterState, ctx: &HostCtx, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "join_code", RL_JOIN_CODE.0, RL_JOIN_CODE.1) {
        return (429, json!({"error": "rate"}));
    }
    // A body that names both doors, or a code of the wrong shape, is the one answer and is charged to the
    // address alone: it looked nothing up.
    let code = if body_has(body, "lobbyId") { None } else { as_str(body, "code").and_then(normalize) };
    let Some(code) = code else {
        return (400, json!({"error": "bad code"}));
    };
    // A spent budget refuses every code, a valid one too: asked before the lookup, the 429 says nothing of the
    // code. MTA's ASE opens past its cap (it stops counting at 100 flooders and answers the rest,
    // Server/mods/deathmatch/logic/ASE.cpp:183); a code scan is the one flood that must not run on, so this
    // door fails closed on purpose, and a streamer's viewers on one live code do not spend the budget.
    if !state.rate.would_allow(MISS_KEY, ctx.now, MISS_WINDOW, ctx.code_miss_per_min) {
        return (429, json!({"error": "busy"}));
    }
    let sid = state.code_index.get(&code).cloned();
    let held = sid.as_deref().filter(|sid| state.lobbies.get(*sid).is_some_and(|lo| lo.code == code));
    let Some(sid) = held.map(str::to_string) else {
        // An index entry with no row behind it is dropped as it is found, and answers as a miss.
        state.code_index.remove(&code);
        state.rate.charge(MISS_KEY, ctx.now, MISS_WINDOW);
        state.code_misses += 1;
        return (404, json!({"error": "no such code"}));
    };
    join_answer(&state.lobbies[&sid], ctx.relays, ip)
}

/// The sweeper's line about the codes that matched no lobby since it last spoke, and the count starts again.
/// None when there were none. A count is all the master says of them: never a line each, never a character.
pub fn miss_line(state: &mut MasterState) -> Option<String> {
    let misses = std::mem::take(&mut state.code_misses);
    (misses > 0).then(|| format!("join code: {misses} codes matched no lobby since the last sweep"))
}

/// `POST /v1/code/renew` `{sessionId, token}`: the host's new code, the old one answering `no such code` at
/// once. The remedy for a code seen on a stream.
pub fn h_code_renew(state: &mut MasterState, ctx: &HostCtx, ip: &str, body: &Value) -> (u16, Value) {
    if !rate_ok(state, ip, "mutate", RL_MUTATE.0, RL_MUTATE.1) {
        return (429, json!({"error": "rate"}));
    }
    let (sid, identity, old, lobby_id) = match auth_by_session(state, body) {
        Some(lo) => (lo.session_id.clone(), lo.host_identity.clone(), lo.code.clone(), lo.lobby_id.clone()),
        None => return (403, json!({"error": "unknown session or bad token"})),
    };
    let fresh = draw(state);
    state.code_index.remove(&old);
    state.code_index.insert(fresh.clone(), sid.clone());
    if let Some(lo) = state.lobbies.get_mut(&sid) {
        lo.code = fresh.clone();
    }
    log(&format!("code renewed for {lobby_id}"));
    let (code, code_tag) = told(ctx.code_secret, &fresh, &identity);
    (200, json!({"ok": true, "code": code, "codeTag": code_tag}))
}

#[cfg(test)]
mod tests {
    use super::{draw, normalize, tag, tag_ok, ALPHABET, CODE_LEN};
    use crate::lobby::MasterState;

    const SECRET: [u8; 32] = [9; 32];
    const KEY: &str = "gen:0000000000000000000000000000000000000000000000000000000000000001";

    #[test]
    fn a_drawn_code_is_eight_characters_of_the_alphabet() {
        let state = MasterState::new();
        let mut seen = std::collections::HashSet::new();
        for _ in 0..2000 {
            let code = draw(&state);
            assert_eq!(code.len(), CODE_LEN);
            assert!(code.bytes().all(|b| ALPHABET.contains(&b)), "{code} left the alphabet");
            seen.insert(code);
        }
        assert!(seen.len() > 1990, "2000 draws gave {} distinct codes", seen.len());
        assert!(!ALPHABET.iter().any(|b| b"01IO".contains(b)), "the alphabet kept a look-alike of 0, 1, I or O");
    }

    #[test]
    fn a_draw_never_returns_a_code_a_live_row_holds() {
        let mut state = MasterState::new();
        for _ in 0..500 {
            let code = draw(&state);
            assert!(!state.code_index.contains_key(&code));
            state.code_index.insert(code, "sid".to_string());
        }
    }

    #[test]
    fn the_normaliser_takes_case_and_one_dash_and_nothing_else() {
        for typed in ["ABCD2345", "abcd2345", "ABCD-2345", "abcd-2345", "AbCd-2345"] {
            assert_eq!(normalize(typed).as_deref(), Some("ABCD2345"), "'{typed}' was refused");
        }
        for typed in [
            "", "ABCD234", "ABCD23456", "ABCD--2345", "ABC-D2345", "ABCD2345-", "-ABCD2345", "ABCD 2345", "ABCD_2345",
            "ABCD-23456", "ABCD-234", "0BCD2345", "1BCD2345", "IBCD2345", "OBCD2345", "ABCD2345\n",
            "\u{410}\u{412}\u{421}\u{414}2345", // Cyrillic look-alikes of A, B, C, D
            "\u{ff21}BCD2345",                  // a full-width A
            "\u{212a}BCD2345",                  // the Kelvin sign, which a Unicode lowercase folds to K
            &"A".repeat(200),
        ] {
            assert_eq!(normalize(typed), None, "'{typed}' was accepted");
        }
    }

    #[test]
    fn a_tag_verifies_only_for_its_code_its_key_and_its_secret() {
        let t = tag(&SECRET, "ABCD2345", KEY);
        assert_eq!(t.len(), 64);
        assert!(tag_ok(&SECRET, "ABCD2345", KEY, &t));
        assert!(!tag_ok(&SECRET, "ABCD2346", KEY, &t), "another code");
        assert!(!tag_ok(&SECRET, "ABCD2345", &KEY.replace("01", "02"), &t), "another key");
        assert!(!tag_ok(&[8; 32], "ABCD2345", KEY, &t), "another secret");
        assert!(!tag_ok(&SECRET, "ABCD2345", KEY, &t.to_uppercase()), "an upper-case tag");
        assert!(!tag_ok(&SECRET, "ABCD2345", KEY, &t[..62]));
        assert!(!tag_ok(&SECRET, "ABCD2345", KEY, ""));
    }
}
