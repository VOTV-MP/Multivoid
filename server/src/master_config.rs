//! The master's own environment: the ports and the secrets it refuses to start without.
//! Read once, at first use, and never mutated -- so every module reads one snapshot.

use crate::common::{canon_host_name, env_int, env_str, identity_shape_ok, log};
use crate::ice::{Relays, TurnRelay};
use std::ffi::OsStr;
use std::net::Ipv4Addr;
use std::sync::LazyLock;

pub struct Config {
    pub port: u16,
    pub signaling_token: String,
    pub signaling_url: String,
    pub stun_uri: String,
    /// `COOP_TURN_RELAYS`: the TURN relays, the first the default. Empty = no relay.
    pub turn_relays: Relays,
    /// The names a lobby proof may have been signed for: `COOP_DOMAIN` first, then each of
    /// `COOP_MASTER_NAME_ALIASES`. `COOP_DOMAIN` is required, so a master that started holds one.
    pub public_names: Vec<String>,
    /// `COOP_MIN_LISTED_PROTO`: a create below it is refused. 0 (the default) refuses nothing.
    pub min_listed_proto: i64,
    /// `COOP_BLOCKED_IDENTITIES`: key identities (`gen:<64 hex>`) the operator keeps off the list.
    pub blocked_identities: Vec<String>,
    /// `COOP_CODE_SECRET` decoded: the key a join code's tag is signed with. Empty only when the master
    /// is about to refuse to start (`code_secret_faults`).
    pub code_secret: Vec<u8>,
    /// `COOP_JOIN_CODE_MISS_PER_MIN`: how many codes that match no lobby the whole master answers a minute.
    pub join_code_miss_per_min: usize,
}

/// The least a code secret is: 32 bytes, 64 hex characters.
pub const CODE_SECRET_MIN_HEX: usize = 64;
/// `COOP_JOIN_CODE_MISS_PER_MIN` when it is not set.
pub const JOIN_CODE_MISS_PER_MIN_DEFAULT: i64 = 600;
/// The most it may be set to: the budget is counted by a scan of the stamps in its window, under the one lock.
pub const JOIN_CODE_MISS_PER_MIN_MAX: i64 = 100_000;

/// `COOP_CODE_SECRET` as written, decoded: hex (either case), an even count of at least 64 characters.
pub fn parse_code_secret(raw: &str) -> Option<Vec<u8>> {
    let s = raw.trim();
    if s.len() < CODE_SECRET_MIN_HEX || s.len() % 2 != 0 {
        return None;
    }
    s.as_bytes()
        .chunks(2)
        .map(|pair| {
            let hi = (pair[0] as char).to_digit(16)?;
            let lo = (pair[1] as char).to_digit(16)?;
            Some(((hi << 4) | lo) as u8)
        })
        .collect()
}

/// What is wrong with `COOP_CODE_SECRET` as written, one line each; empty when it may start. The value
/// is never part of a line.
pub fn code_secret_faults(raw: &str) -> Vec<String> {
    if raw.trim().is_empty() {
        return vec!["COOP_CODE_SECRET not set -- a join code's tag has no key to be signed with".to_string()];
    }
    if parse_code_secret(raw).is_none() {
        return vec![format!(
            "COOP_CODE_SECRET is not hex of an even length, at least {CODE_SECRET_MIN_HEX} characters (32 bytes)"
        )];
    }
    Vec::new()
}

/// Whether a (canonical) name points back at the machine that dials it: `localhost`, a 0.0.0.0 or
/// 127.x literal (the short forms `127.1` and `127.0.1` too, which the system resolver reads as
/// loopback), the IPv6 loopback and its IPv4-mapped form. Such a name is a dev master's, never a
/// production one's.
pub fn is_loopback_name(name: &str) -> bool {
    if name == "localhost" || name.ends_with(".localhost") || name == "0.0.0.0" {
        return true;
    }
    let inner = name.strip_prefix('[').and_then(|n| n.strip_suffix(']')).unwrap_or(name);
    if inner == "::1" {
        return true;
    }
    let v4 = inner.strip_prefix("::ffff:").unwrap_or(inner);
    let octets: Vec<&str> = v4.split('.').collect();
    (2..=4).contains(&octets.len())
        && octets.iter().all(|o| !o.is_empty() && o.len() <= 3 && o.bytes().all(|b| b.is_ascii_digit()))
        && octets[0].parse::<u16>() == Ok(127)
}

/// The names a master answers to: `domain` (canonicalised, kept whatever it is) then the comma
/// list `aliases`, each trimmed and lower-cased. An alias that is empty is skipped, a loopback
/// one is refused and named in the second list (the caller logs it), a repeat is dropped.
pub fn parse_public_names(domain: &str, aliases: &str) -> (Vec<String>, Vec<String>) {
    let mut names = Vec::new();
    let mut refused = Vec::new();
    let domain = canon_host_name(domain);
    if !domain.is_empty() {
        names.push(domain);
    }
    for alias in aliases.split(',').map(canon_host_name).filter(|a| !a.is_empty()) {
        if is_loopback_name(&alias) {
            refused.push(alias);
        } else if !names.contains(&alias) {
            names.push(alias);
        }
    }
    (names, refused)
}

/// Why a written name is not a bare host name, or None. The name a client signs is the host of the
/// URL it dialled, so a URL, a path, a login, a bracketed literal or a ':' left after the optional
/// port would match no client for good while the master ran and answered `/healthz`: a production
/// master's name is a DNS name or an IPv4 literal. `with_port` lets one trailing ':digits' through
/// (an alias is often copied from a `host:port` entry; it is stripped when names are compared).
fn name_fault(written: &str, with_port: bool) -> Option<&'static str> {
    let s = written.trim();
    if s.contains("://") || s.contains(['/', '@', '[', ']']) || s.chars().any(char::is_whitespace) {
        return Some("is not a bare host name (no scheme, path, login, brackets or spaces)");
    }
    if !s.is_ascii() {
        return Some("is not a bare host name (plain ASCII only)");
    }
    let host = match s.rsplit_once(':') {
        Some((h, p)) if with_port && !p.is_empty() && p.bytes().all(|b| b.is_ascii_digit()) => h,
        _ => s,
    };
    if host.contains(':') {
        return Some(if with_port {
            "is not a bare host name (no IPv6 literal; a port is digits only)"
        } else {
            "is not a bare host name (no ':' at all: no port, no IPv6 literal)"
        });
    }
    if host.strip_suffix('.').unwrap_or(host).is_empty() {
        return Some("is not a bare host name (empty)");
    }
    None
}

/// What is wrong with the master's settings, one line each; empty when it may start. `domain` is
/// `COOP_DOMAIN` as written and is required (aliases are additional names, never a substitute);
/// `aliases` is `COOP_MASTER_NAME_ALIASES` as written, every non-empty entry held to the same rules
/// as the domain bar an allowed ':port'. `floor` is `COOP_MIN_LISTED_PROTO` as written ("" when
/// unset): a value that is not a decimal number would otherwise read as 0 and silently lift it.
pub fn config_faults(domain: &str, aliases: &str, floor: &str) -> Vec<String> {
    let mut faults = Vec::new();
    let d = domain.trim();
    if d.is_empty() {
        faults.push("COOP_DOMAIN not set -- a lobby proof names its master and this one has no name".to_string());
    } else if let Some(why) = name_fault(d, false) {
        faults.push(format!("COOP_DOMAIN '{d}' {why}"));
    }
    for a in aliases.split(',').map(str::trim).filter(|a| !a.is_empty()) {
        if let Some(why) = name_fault(a, true) {
            faults.push(format!("COOP_MASTER_NAME_ALIASES entry '{a}' {why}"));
        }
    }
    let f = floor.trim();
    if !f.is_empty() && !(f.bytes().all(|b| b.is_ascii_digit()) && f.parse::<i64>().is_ok()) {
        faults.push(format!("COOP_MIN_LISTED_PROTO '{f}' is not a decimal number"));
    }
    faults
}

/// The identities of `COOP_BLOCKED_IDENTITIES` as written: a comma list, each entry trimmed, an empty
/// one skipped, a repeat dropped. An entry that is not `gen:<64 lower-case hex>` is named in the
/// second list (the caller refuses to start on it: a block that silently matched nothing is worse
/// than none).
pub fn parse_blocked_identities(spec: &str) -> (Vec<String>, Vec<String>) {
    let mut blocked = Vec::new();
    let mut invalid = Vec::new();
    for entry in spec.split(',').map(str::trim).filter(|e| !e.is_empty()) {
        if !identity_shape_ok(entry) {
            invalid.push(entry.to_string());
        } else if !blocked.iter().any(|b| b == entry) {
            blocked.push(entry.to_string());
        }
    }
    (blocked, invalid)
}

/// What is wrong with `COOP_BLOCKED_IDENTITIES` as written, one line each; empty when it may start.
pub fn blocked_faults(spec: &str) -> Vec<String> {
    parse_blocked_identities(spec)
        .1
        .iter()
        .map(|e| format!("COOP_BLOCKED_IDENTITIES entry '{e}' is not a key identity (gen: and 64 lower-case hex)"))
        .collect()
}

/// The most relays `COOP_TURN_RELAYS` names, and the longest id.
pub const MAX_TURN_RELAYS: usize = 8;
pub const MAX_RELAY_ID: usize = 8;

/// Whether `s` is `host:port`: an IPv4 literal or a DNS name, and a port of 1 to 65535. A host of digits and
/// dots alone is read as a literal; a name is labels of letters, digits and inner hyphens.
fn relay_address_ok(s: &str) -> bool {
    let Some((host, port)) = s.rsplit_once(':') else { return false };
    let host_ok = if host.bytes().all(|b| b.is_ascii_digit() || b == b'.') {
        host.parse::<Ipv4Addr>().is_ok()
    } else {
        host.split('.').all(|label| {
            !label.is_empty()
                && !label.starts_with('-')
                && !label.ends_with('-')
                && label.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-')
        })
    };
    let port_ok = !port.is_empty() && port.bytes().all(|b| b.is_ascii_digit()) && port.parse::<u16>().is_ok_and(|p| p > 0);
    host_ok && port_ok
}

/// `COOP_TURN_RELAYS` as written: a comma list of `id|address|secret`, the address `host:port` with an
/// optional `turn:` in front, the secret everything after the second bar. Each entry is trimmed and an
/// empty one skipped. The second list names what is wrong, by the entry's number and never its text (it
/// holds a secret); the caller refuses to start on it.
pub fn parse_turn_relays(spec: &str) -> (Vec<TurnRelay>, Vec<String>) {
    let mut relays: Vec<TurnRelay> = Vec::new();
    let mut faults = Vec::new();
    for (at, entry) in spec.split(',').enumerate() {
        let entry = entry.trim();
        if entry.is_empty() {
            continue;
        }
        let n = at + 1;
        let mut parts = entry.splitn(3, '|');
        let (Some(id), Some(address), Some(secret)) = (parts.next(), parts.next(), parts.next()) else {
            faults.push(format!("COOP_TURN_RELAYS entry {n} is not id|address|secret"));
            continue;
        };
        let address = address.strip_prefix("turn:").unwrap_or(address);
        let why = if id.is_empty()
            || id.len() > MAX_RELAY_ID
            || !id.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit())
        {
            Some("has an id that is not 1 to 8 of a-z and 0-9")
        } else if relays.iter().any(|r| r.id == id) {
            Some("repeats an id")
        } else if !relay_address_ok(address) {
            Some("has an address that is not host:port")
        } else if secret.is_empty() {
            Some("has no secret")
        } else if secret.contains(char::is_whitespace) {
            // A forgotten comma reads the next entry into this one's secret.
            Some("has white space in its secret")
        } else {
            None
        };
        match why {
            Some(why) => faults.push(format!("COOP_TURN_RELAYS entry {n} {why}")),
            None => relays.push(TurnRelay { id: id.into(), address: address.into(), secret: secret.into() }),
        }
    }
    if relays.len() > MAX_TURN_RELAYS {
        faults.push(format!("COOP_TURN_RELAYS names more than {MAX_TURN_RELAYS} relays"));
    }
    (relays, faults)
}

/// What the start makes of the TURN settings: what is wrong, one line each (empty when the master may
/// start), and the warning to say when it does. `relays` is `COOP_TURN_RELAYS` as read (None when it is not
/// in the environment at all); `old_set` says whether `COOP_TURN_URI` or `COOP_TURN_SECRET`, which it
/// replaces, is. An old setting alone refuses the start: ignoring it would take a relay away without a word.
pub fn turn_start(relays: Option<&OsStr>, old_set: bool) -> (Vec<String>, Option<&'static str>) {
    let faults = match relays.map(OsStr::to_str) {
        Some(Some(spec)) => parse_turn_relays(spec).1,
        Some(None) => vec!["COOP_TURN_RELAYS is not valid Unicode".to_string()],
        None if old_set => vec!["COOP_TURN_URI and COOP_TURN_SECRET are replaced by one setting: write \
             COOP_TURN_RELAYS=us|<the address in COOP_TURN_URI>|<the value of COOP_TURN_SECRET> and take \
             the two out"
            .to_string()],
        None => Vec::new(),
    };
    let warning = old_set.then_some("COOP_TURN_URI and COOP_TURN_SECRET are not read; COOP_TURN_RELAYS is");
    (faults, warning)
}

impl Config {
    fn from_env() -> Config {
        let (public_names, refused) =
            parse_public_names(&env_str("COOP_DOMAIN", ""), &env_str("COOP_MASTER_NAME_ALIASES", ""));
        for alias in &refused {
            log(&format!("WARN: COOP_MASTER_NAME_ALIASES entry '{alias}' refused (a loopback name)"));
        }
        Config {
            port: env_int("COOP_MASTER_PORT", 10001) as u16,
            signaling_token: env_str("COOP_SIGNALING_TOKEN", ""),
            signaling_url: env_str("COOP_SIGNALING_URL", ""),
            stun_uri: env_str("COOP_STUN_URI", ""),
            turn_relays: Relays(parse_turn_relays(&env_str("COOP_TURN_RELAYS", "")).0),
            public_names,
            min_listed_proto: env_int("COOP_MIN_LISTED_PROTO", 0).max(0),
            blocked_identities: parse_blocked_identities(&env_str("COOP_BLOCKED_IDENTITIES", "")).0,
            code_secret: parse_code_secret(&env_str("COOP_CODE_SECRET", "")).unwrap_or_default(),
            join_code_miss_per_min: env_int("COOP_JOIN_CODE_MISS_PER_MIN", JOIN_CODE_MISS_PER_MIN_DEFAULT)
                .clamp(1, JOIN_CODE_MISS_PER_MIN_MAX) as usize,
        }
    }
}

pub static CFG: LazyLock<Config> = LazyLock::new(Config::from_env);

#[cfg(test)]
mod tests {
    use super::{
        blocked_faults, code_secret_faults, config_faults, is_loopback_name, parse_blocked_identities, parse_code_secret,
        parse_public_names, parse_turn_relays, turn_start,
    };
    use std::ffi::{OsStr, OsString};

    fn relay_faults(written: Option<&str>, old_set: bool) -> Vec<String> {
        turn_start(written.map(OsStr::new), old_set).0
    }

    #[cfg(windows)]
    fn not_unicode() -> OsString {
        std::os::windows::ffi::OsStringExt::from_wide(&[0xd800])
    }

    #[cfg(unix)]
    fn not_unicode() -> OsString {
        std::os::unix::ffi::OsStringExt::from_vec(vec![0xff])
    }

    #[test]
    fn the_relay_list_is_read_entry_by_entry_and_keeps_its_order() {
        let (relays, faults) = parse_turn_relays(" us|turn:192.0.2.1:3478|se|cret ,, eu2|relay.example:3479|k ");
        assert!(faults.is_empty(), "{faults:?}");
        let read: Vec<_> = relays.iter().map(|r| (r.id.as_str(), r.address.as_str(), r.secret.as_str())).collect();
        assert_eq!(read, vec![("us", "192.0.2.1:3478", "se|cret"), ("eu2", "relay.example:3479", "k")]);
        for none in ["", "  ", " , ,"] {
            let (relays, faults) = parse_turn_relays(none);
            assert!(relays.is_empty() && faults.is_empty(), "'{none}' named something: {faults:?}");
        }
    }

    #[test]
    fn a_malformed_relay_entry_is_named_by_its_number_and_never_by_its_text() {
        let good = "us|192.0.2.1:3478|k";
        for bad in [
            "hunter2",
            "us|192.0.2.1:3478",
            "US|192.0.2.1:3478|hunter2",
            "|192.0.2.1:3478|hunter2",
            "ninechars|192.0.2.1:3478|hunter2",
            "e-u|192.0.2.1:3478|hunter2",
            "eu|192.0.2.1|hunter2",
            "eu|192.0.2.1:0|hunter2",
            "eu|192.0.2.1:65536|hunter2",
            "eu|192.0.2.1:+80|hunter2",
            "eu|:3478|hunter2",
            "eu|[2001:db8::1]:3478|hunter2",
            "eu|192.0.2.1:3478?transport=udp|hunter2",
            "eu|192.0.2.1:3478|",
            "eu|999.0.2.1:3478|hunter2",
            "eu|192.0.2:3478|hunter2",
            "eu|relay..example:3478|hunter2",
            "eu|relay.example.:3478|hunter2",
            "eu|-relay.example:3478|hunter2",
            "eu|relay-.example:3478|hunter2",
            "eu|192.0.2.1:3478|hunter2 as|192.0.2.1:3478|hunter2",
            "eu|192.0.2.1:3478|hunter2\tmore",
        ] {
            let faults = relay_faults(Some(&format!("{good},{bad}").replace("us|", "de|")), false);
            assert_eq!(faults.len(), 1, "'{bad}' was accepted: {faults:?}");
            assert!(faults[0].contains("entry 2 "), "{}", faults[0]);
            assert!(!faults[0].contains("hunter2") && !faults[0].contains("192.0.2"), "the fault printed the entry");
        }
        assert_eq!(relay_faults(Some(&format!("{good},{good}")), false), vec!["COOP_TURN_RELAYS entry 2 repeats an id"]);
        let nine: Vec<String> = (0..9).map(|i| format!("r{i}|192.0.2.1:3478|k")).collect();
        assert!(relay_faults(Some(&nine[..8].join(",")), false).is_empty());
        assert_eq!(relay_faults(Some(&nine.join(",")), false).len(), 1, "nine relays were accepted");
    }

    #[test]
    fn an_old_relay_setting_alone_refuses_the_start_and_beside_the_new_one_does_not() {
        let faults = relay_faults(None, true);
        assert_eq!(faults.len(), 1);
        assert!(faults[0].contains("COOP_TURN_RELAYS=us|"), "{}", faults[0]);
        assert!(relay_faults(None, false).is_empty());
        assert!(relay_faults(Some(""), true).is_empty(), "set but empty is still set");
        assert!(relay_faults(Some("us|192.0.2.1:3478|k"), true).is_empty());
    }

    #[test]
    fn the_start_refuses_a_relay_setting_it_cannot_read_and_warns_of_an_old_one() {
        let good = Some(OsStr::new("us|192.0.2.1:3478|k"));
        assert_eq!(turn_start(good, false), (Vec::new(), None));
        let (faults, warning) = turn_start(good, true);
        assert!(faults.is_empty() && warning.is_some_and(|w| w.contains("are not read")));
        assert_eq!(turn_start(Some(OsStr::new("hunter2")), false).0.len(), 1, "a malformed entry started");
        let faults = turn_start(Some(&not_unicode()), false).0;
        assert_eq!(faults, vec!["COOP_TURN_RELAYS is not valid Unicode"]);
    }

    #[test]
    fn a_code_secret_is_hex_of_at_least_32_bytes_and_a_fault_never_prints_it() {
        let good = "ab".repeat(32);
        assert_eq!(parse_code_secret(&good).map(|k| k.len()), Some(32));
        assert_eq!(parse_code_secret(&format!(" {} ", "AB".repeat(40))).map(|k| k.len()), Some(40));
        assert!(code_secret_faults(&good).is_empty());
        for bad in ["", "  ", &"ab".repeat(31), &format!("{good}a"), &format!("{good}zz"), &"é".repeat(40)] {
            let faults = code_secret_faults(bad);
            assert_eq!(faults.len(), 1, "'{bad}' was accepted");
            assert!(parse_code_secret(bad).is_none());
            assert!(bad.trim().is_empty() || !faults[0].contains(bad), "the fault printed the secret");
        }
    }

    #[test]
    fn loopback_names_are_recognised() {
        for n in [
            "localhost", "dev.localhost", "127.0.0.1", "127.1.2.3", "0.0.0.0", "::1", "[::1]", "127.1", "127.0.1",
            "::ffff:127.0.0.1", "[::ffff:127.0.0.1]",
        ] {
            assert!(is_loopback_name(n), "{n} should be loopback");
        }
        for n in [
            "master.multivoid.dev", "203.0.113.7", "128.0.0.1", "1270.0.0.1", "127", "128.1", "::ffff:128.0.0.1",
            "localhost.example",
        ] {
            assert!(!is_loopback_name(n), "{n} should not be loopback");
        }
    }

    #[test]
    fn the_domain_comes_first_and_aliases_are_trimmed_and_lower_cased() {
        let (names, refused) =
            parse_public_names(" Master.Multivoid.dev ", " 203.0.113.7:10443 , Dev.Example ,, master.multivoid.dev");
        assert_eq!(names, vec!["master.multivoid.dev", "203.0.113.7", "dev.example"]);
        assert!(refused.is_empty());
    }

    #[test]
    fn a_loopback_alias_is_refused_and_named() {
        let (names, refused) = parse_public_names("master.multivoid.dev", "localhost,127.0.0.1:1,203.0.113.7");
        assert_eq!(names, vec!["master.multivoid.dev", "203.0.113.7"]);
        assert_eq!(refused, vec!["localhost", "127.0.0.1"]);
    }

    #[test]
    fn no_domain_and_no_alias_is_no_name() {
        assert!(parse_public_names("", "").0.is_empty());
        assert!(parse_public_names("  ", " , ").0.is_empty());
    }

    #[test]
    fn a_domain_must_be_a_bare_host_and_a_floor_a_decimal_number() {
        for d in ["master.multivoid.dev", " Master.Multivoid.dev ", "master.multivoid.dev.", "203.0.113.7"] {
            assert!(config_faults(d, "", "").is_empty(), "'{d}' was refused");
        }
        for d in [
            "https://master.multivoid.dev",
            "master.multivoid.dev/v1",
            "user@master.multivoid.dev",
            "master.multivoid.dev:10443",
            "master.multivoid.dev:abc",
            "[::1]:10443",
            "[2001:db8::1]",
            "2001:db8::1",
            "master multivoid.dev",
            "b\u{fc}cher.example",
            ".",
        ] {
            assert_eq!(config_faults(d, "", "").len(), 1, "'{d}' was accepted");
        }
        for f in ["", " ", "0", "230", " 230 "] {
            assert!(config_faults("a.example", "", f).is_empty(), "floor '{f}' was refused");
        }
        for f in ["abc", "23x", "-1", "2.5", "99999999999999999999"] {
            assert_eq!(config_faults("a.example", "", f).len(), 1, "floor '{f}' was accepted");
        }
        assert_eq!(config_faults("https://a.example", "", "x").len(), 2, "both faults are named");
    }

    #[test]
    fn the_domain_is_required_and_aliases_do_not_stand_in_for_it() {
        for d in ["", "  "] {
            assert_eq!(config_faults(d, "", "").len(), 1, "'{d}' was accepted");
            assert_eq!(config_faults(d, "203.0.113.7", "").len(), 1, "an alias stood in for '{d}'");
        }
    }

    #[test]
    fn an_alias_is_held_to_the_domains_rules_and_may_carry_a_port() {
        for a in ["", " , ,", "203.0.113.7:10443", " Dev.Example , 203.0.113.7:1 ", "dev.example.", "localhost,127.0.0.1:1"] {
            assert!(config_faults("a.example", a, "").is_empty(), "aliases '{a}' were refused");
        }
        for a in [
            "https://dev.example",
            "dev.example/v1",
            "user@dev.example",
            "dev.example:abc",
            "dev.example:",
            "dev.example:1:2",
            "[::1]",
            "[2001:db8::1]:10443",
            "2001:db8::1",
            "dev example",
            "b\u{fc}cher.example",
        ] {
            assert_eq!(config_faults("a.example", a, "").len(), 1, "alias '{a}' was accepted");
        }
        let two = config_faults("a.example", "ok.example,https://x.example,y.example:abc", "");
        assert_eq!(two.len(), 2, "each bad entry is named: {two:?}");
        assert!(two[0].contains("https://x.example") && two[1].contains("y.example:abc"));
    }

    #[test]
    fn the_block_list_is_a_trimmed_comma_list_of_key_identities() {
        let (a, b) = (format!("gen:{}", "ab".repeat(32)), format!("gen:{}", "01".repeat(32)));
        let (blocked, invalid) = parse_blocked_identities(&format!(" {a} ,, {b},{a}"));
        assert_eq!(blocked, vec![a, b]);
        assert!(invalid.is_empty());
        assert!(parse_blocked_identities("").0.is_empty() && parse_blocked_identities(" , ").0.is_empty());
        assert!(blocked_faults("").is_empty());
    }

    #[test]
    fn a_block_entry_that_is_not_a_key_identity_refuses_the_start() {
        let good = format!("gen:{}", "ab".repeat(32));
        for bad in [
            "h0123456789abcdef".to_string(),
            "ab".repeat(32),
            format!("gen:{}", "AB".repeat(32)),
            format!("gen:{}", "ab".repeat(31)),
            format!("{good}0"),
        ] {
            let faults = blocked_faults(&format!("{good},{bad}"));
            assert_eq!(faults.len(), 1, "'{bad}' was accepted: {faults:?}");
            assert!(faults[0].contains(&bad));
        }
        assert_eq!(blocked_faults("x,y").len(), 2, "each bad entry is named");
    }
}
