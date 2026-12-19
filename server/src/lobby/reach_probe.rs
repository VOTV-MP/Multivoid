//! What the master sends to a Direct host's address and how it reads the answer: the target parse, the
//! hand-written GNS challenge request, the bounds-checked reply parser and the UDP probe.
//!
//! A GNS listen socket answers a connectionless ChallengeRequest from any source, with no rate limit and
//! no application callback (`steamnetworkingsockets_udp.cpp:272-299`), so the probe needs nothing from the
//! mod and links no GNS. Layouts are pinned by the golden tests below against the vendored `.proto`:
//! the request is message id 32, a u16 little-endian length, then the protobuf (`connection_id` fixed32,
//! `my_timestamp` fixed64), zero-padded to 512 bytes; the reply is message id 33 and the protobuf with no
//! length header and no padding (`connection_id`, `challenge`, `your_timestamp`, `protocol_version`).
//!
//! MTA's clients query each row's own port themselves (Client/core/ServerBrowser/CServerList.cpp:490-595);
//! here the master does, because a Brokered row has no address a client could query and a per-row client
//! probe would cost a punch per Automatic host and hand the viewer's address to every host in the list.
//! MTA's master does send a per-row "responding" flag (CServerBrowser.RemoteMasterServer.cpp:526-533), but the
//! client takes it as a hint for its own retries and never hides a row by it; here the check GATES the list,
//! which is the arc's purpose (rows of strangers). Source SDK has no master-side check to follow.

use super::reach::Outcome;
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::time::Duration;
use tokio::net::UdpSocket;
use tokio::time::{timeout_at, Instant};

const REQUEST_ID: u8 = 32;
const REPLY_ID: u8 = 33;
pub const REQUEST_LEN: usize = 512;
const SENDS: usize = 3;
const SEND_GAP: Duration = Duration::from_secs(1);
// A reply is about 26 bytes; anything a socket hands over past this is garbage by construction.
const REPLY_MAX: usize = 1024;

/// Why a Direct row's address is never probed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refusal {
    Unparsable,
    BadPort,
    Unspecified,
    Multicast,
    Broadcast,
    /// A private, loopback or link-local address that came from a proxy header: it says nothing about
    /// the sender, so probing it would be a probe of whatever sits at that address on the master's side.
    PrivateFromHeader,
}

/// An address with an IPv4-mapped IPv6 form folded to the IPv4 one.
pub fn normalize(ip: IpAddr) -> IpAddr {
    match ip {
        IpAddr::V6(v6) => v6.to_ipv4_mapped().map_or(ip, IpAddr::V4),
        v4 => v4,
    }
}

pub fn parse_ip(text: &str) -> Option<IpAddr> {
    text.trim().parse::<IpAddr>().ok().map(normalize)
}

/// RFC 1918, 100.64/10, 127/8, 169.254/16, fc00::/7, fe80::/10 and ::1.
pub fn is_private(ip: IpAddr) -> bool {
    match normalize(ip) {
        IpAddr::V4(v4) => {
            let o = v4.octets();
            v4.is_private() || v4.is_loopback() || v4.is_link_local() || (o[0] == 100 && (64..128).contains(&o[1]))
        }
        IpAddr::V6(v6) => {
            let first = v6.segments()[0];
            v6.is_loopback() || (first & 0xfe00) == 0xfc00 || (first & 0xffc0) == 0xfe80
        }
    }
}

/// The socket address a Direct row is probed at, or why it is not. The address is the row's own `ip`, never
/// a name and never the body's: it is parsed, IPv4-mapped IPv6 is normalised, and unspecified, multicast and
/// broadcast addresses are refused. A private target is probed only when the TCP peer itself was that
/// address (`from_header` false: then the peer IS the target by construction); an address taken from a
/// proxy header is never trusted into the private ranges. That keeps a self-hosted LAN master and the rig's
/// loopback master working without letting a header aim the master at its own network.
pub fn direct_target(ip: &str, port: i64, from_header: bool, peer: IpAddr) -> Result<SocketAddr, Refusal> {
    let target = parse_ip(ip).ok_or(Refusal::Unparsable)?;
    let port = u16::try_from(port).ok().filter(|p| *p >= 1024).ok_or(Refusal::BadPort)?;
    if target.is_unspecified() {
        return Err(Refusal::Unspecified);
    }
    if target.is_multicast() {
        return Err(Refusal::Multicast);
    }
    if target == IpAddr::V4(Ipv4Addr::BROADCAST) {
        return Err(Refusal::Broadcast);
    }
    if is_private(target) && (from_header || normalize(peer) != target) {
        return Err(Refusal::PrivateFromHeader);
    }
    Ok(SocketAddr::new(target, port))
}

/// The address a joiner dials: `ip:port`, with the brackets an IPv6 literal needs and an IPv4-mapped one
/// folded to its IPv4 form. An address that does not parse is kept as written.
pub fn dial_string(ip: &str, port: i64) -> String {
    match (parse_ip(ip), u16::try_from(port)) {
        (Some(ip), Ok(port)) => SocketAddr::new(ip, port).to_string(),
        _ => format!("{ip}:{port}"),
    }
}

/// The ChallengeRequest: id 32, the protobuf's length, then `connection_id` and `my_timestamp`, padded.
pub fn encode_request(conn_id: u32, timestamp: u64) -> [u8; REQUEST_LEN] {
    let mut out = [0u8; REQUEST_LEN];
    out[0] = REQUEST_ID;
    out[1] = 14;
    out[2] = 0;
    out[3] = 0x0d; // field 1, fixed32
    out[4..8].copy_from_slice(&conn_id.to_le_bytes());
    out[8] = 0x19; // field 3, fixed64
    out[9..17].copy_from_slice(&timestamp.to_le_bytes());
    out
}

/// A ChallengeReply's fields, each present only when the packet carried it with its own wire type.
#[derive(Debug, Default, PartialEq, Eq)]
pub struct Reply {
    pub conn_id: Option<u32>,
    pub challenge: Option<u64>,
    pub your_timestamp: Option<u64>,
    pub protocol_version: Option<u64>,
}

fn varint(bytes: &[u8], at: &mut usize) -> Option<u64> {
    let mut value = 0u64;
    for shift in (0..64).step_by(7) {
        let byte = *bytes.get(*at)?;
        *at += 1;
        value |= u64::from(byte & 0x7f) << shift;
        if byte & 0x80 == 0 {
            return Some(value);
        }
    }
    None
}

fn take<const N: usize>(bytes: &[u8], at: &mut usize) -> Option<[u8; N]> {
    let end = at.checked_add(N)?;
    let out = bytes.get(*at..end)?.try_into().ok()?;
    *at = end;
    Some(out)
}

/// Read a reply packet: id 33, then the protobuf. None for any other id and for any packet that is
/// truncated, oversized or not a well-formed message; every read is bounds-checked, so nothing a host or
/// a stranger sends can panic the master.
pub fn parse_reply(packet: &[u8]) -> Option<Reply> {
    if packet.len() > REPLY_MAX || *packet.first()? != REPLY_ID {
        return None;
    }
    let body = &packet[1..];
    let (mut at, mut reply) = (0usize, Reply::default());
    while at < body.len() {
        let tag = varint(body, &mut at)?;
        let (field, wire) = (tag >> 3, tag & 7);
        match wire {
            0 => {
                let v = varint(body, &mut at)?;
                if field == 4 {
                    reply.protocol_version = Some(v);
                }
            }
            1 => {
                let v = u64::from_le_bytes(take::<8>(body, &mut at)?);
                match field {
                    2 => reply.challenge = Some(v),
                    3 => reply.your_timestamp = Some(v),
                    _ => {}
                }
            }
            5 => {
                let v = u32::from_le_bytes(take::<4>(body, &mut at)?);
                if field == 1 {
                    reply.conn_id = Some(v);
                }
            }
            2 => {
                let len = usize::try_from(varint(body, &mut at)?).ok()?;
                at = at.checked_add(len).filter(|end| *end <= body.len())?;
            }
            _ => return None,
        }
    }
    Some(reply)
}

/// Whether a reply answers the request that carried these two values: a stranger who cannot see the
/// request cannot echo both.
pub fn echoes(reply: &Reply, conn_id: u32, timestamp: u64) -> bool {
    reply.conn_id == Some(conn_id) && reply.your_timestamp == Some(timestamp)
}

fn random_u64() -> u64 {
    let mut buf = [0u8; 8];
    getrandom::getrandom(&mut buf).expect("OS CSPRNG unavailable");
    u64::from_le_bytes(buf)
}

fn random_conn_id() -> u32 {
    loop {
        let id = random_u64() as u32;
        if id != 0 {
            return id; // the listen socket drops a request whose connection id is 0
        }
    }
}

/// One probe: up to three requests a second apart, each answered or not. A reply counts only from the exact
/// socket address asked and only when it echoes both random values. No socket for the family and no route
/// are NO INFORMATION: they say nothing about the host.
///
/// The probe's own socket binds the loopback address when the target is loopback and the family's
/// unspecified address otherwise: a dev master on a machine with a firewall must not bind a wide address
/// to probe its own loopback.
pub async fn probe_direct(target: SocketAddr) -> Outcome {
    let local: SocketAddr = match (target.ip().is_loopback(), target.is_ipv4()) {
        (true, true) => ([127, 0, 0, 1], 0).into(),
        (true, false) => (std::net::Ipv6Addr::LOCALHOST, 0).into(),
        (false, true) => ([0, 0, 0, 0], 0).into(),
        (false, false) => (std::net::Ipv6Addr::UNSPECIFIED, 0).into(),
    };
    let Ok(socket) = UdpSocket::bind(local).await else { return Outcome::NoInfo };
    let (conn_id, timestamp) = (random_conn_id(), random_u64());
    let request = encode_request(conn_id, timestamp);
    for _ in 0..SENDS {
        if socket.send_to(&request, target).await.is_err() {
            return Outcome::NoInfo;
        }
        let deadline = Instant::now() + SEND_GAP;
        let mut buf = [0u8; REPLY_MAX + 1];
        loop {
            match timeout_at(deadline, socket.recv_from(&mut buf)).await {
                // A reply from anywhere else, or one that does not echo us, is not an answer: keep waiting.
                Ok(Ok((n, from))) => {
                    if from == target && parse_reply(&buf[..n]).is_some_and(|r| echoes(&r, conn_id, timestamp)) {
                        return Outcome::Reached;
                    }
                }
                // The platform reporting an ICMP refusal, or the second's end: the next request.
                Ok(Err(_)) | Err(_) => break,
            }
        }
    }
    Outcome::Failed
}

#[cfg(test)]
mod tests {
    use super::*;

    const GOLDEN_REQUEST_HEAD: [u8; 17] =
        [0x20, 0x0e, 0x00, 0x0d, 0x04, 0x03, 0x02, 0x01, 0x19, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11];

    /// A ChallengeReply as the listen socket writes it: id 33 and the protobuf, 26 bytes.
    fn golden_reply(conn_id: u32, timestamp: u64) -> Vec<u8> {
        let mut out = vec![0x21, 0x0d];
        out.extend_from_slice(&conn_id.to_le_bytes());
        out.push(0x11);
        out.extend_from_slice(&0x0102_0304_0506_0708u64.to_le_bytes());
        out.push(0x19);
        out.extend_from_slice(&timestamp.to_le_bytes());
        out.extend_from_slice(&[0x20, 0x01]);
        out
    }

    #[test]
    fn the_request_is_the_vendored_protos_bytes_padded_to_512() {
        let r = encode_request(0x0102_0304, 0x1122_3344_5566_7788);
        assert_eq!(&r[..17], &GOLDEN_REQUEST_HEAD);
        assert_eq!(r.len(), 512);
        assert!(r[17..].iter().all(|b| *b == 0), "the padding is not zeros");
        assert_eq!(u16::from_le_bytes([r[1], r[2]]), 14, "the length header names the protobuf");
    }

    #[test]
    fn the_26_byte_reply_parses_into_its_four_fields() {
        let packet = golden_reply(0xdead_beef, 0x1122_3344_5566_7788);
        assert_eq!(packet.len(), 26);
        let reply = parse_reply(&packet).expect("a golden reply was refused");
        assert_eq!(reply.conn_id, Some(0xdead_beef));
        assert_eq!(reply.challenge, Some(0x0102_0304_0506_0708));
        assert_eq!(reply.your_timestamp, Some(0x1122_3344_5566_7788));
        assert_eq!(reply.protocol_version, Some(1));
        assert!(echoes(&reply, 0xdead_beef, 0x1122_3344_5566_7788));
        assert!(!echoes(&reply, 0xdead_beef, 1), "a wrong timestamp was echoed");
        assert!(!echoes(&reply, 1, 0x1122_3344_5566_7788), "a wrong connection id was echoed");
    }

    #[test]
    fn a_truncated_oversized_or_garbage_reply_is_refused_and_never_panics() {
        let packet = golden_reply(7, 9);
        // The first 24 bytes carry the id and the three echoed fields; the 25th starts protocol_version. A
        // prefix that cuts a field is refused or echoes less, and a cut after the fields still echoes.
        for cut in 0..packet.len() {
            match parse_reply(&packet[..cut]) {
                Some(r) if cut < 24 => assert!(!echoes(&r, 7, 9), "a {cut}-byte prefix echoed both values"),
                Some(r) => assert!(echoes(&r, 7, 9) && r.protocol_version.is_none(), "cut {cut}"),
                None => {}
            }
        }
        assert!(parse_reply(&[]).is_none());
        assert!(parse_reply(&[0x21, 0x0d, 1]).is_none(), "a cut fixed32 was read");
        assert!(parse_reply(&[0x20, 0x0d, 1, 2, 3, 4]).is_none(), "another message id was read");
        let mut oversized = golden_reply(7, 9);
        oversized.resize(REPLY_MAX + 1, 0);
        assert!(parse_reply(&oversized).is_none(), "an oversized packet was read");
        // A length-delimited field that claims more than the packet holds, and a varint that never ends.
        assert!(parse_reply(&[0x21, 0x12, 0xff, 0x7f, 1]).is_none());
        assert!(parse_reply(&[0x21, 0x20, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff]).is_none());
        // A deterministic pile of garbage after a valid id.
        let mut seed = 0x9e37_79b9_7f4a_7c15u64;
        for len in 0..200 {
            let mut junk = vec![0x21u8];
            for _ in 0..len {
                seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                junk.push((seed >> 33) as u8);
            }
            if let Some(r) = parse_reply(&junk) {
                assert!(!echoes(&r, 0x1234_5678, 0x9abc_def0), "garbage echoed a random pair");
            }
        }
    }

    #[test]
    fn a_field_with_the_wrong_wire_type_is_not_read_as_the_field() {
        // conn_id sent as a varint, not as a fixed32: it must not read as an echo.
        let mut packet = vec![0x21, 0x08, 0x07];
        packet.push(0x19);
        packet.extend_from_slice(&9u64.to_le_bytes());
        let reply = parse_reply(&packet).expect("a well-formed message was refused");
        assert_eq!(reply.conn_id, None);
        assert!(!echoes(&reply, 7, 9));
    }

    fn peer(s: &str) -> IpAddr {
        s.parse().unwrap()
    }

    #[test]
    fn the_target_is_the_rows_address_normalised_and_bounded() {
        let ok = |ip: &str, from_header: bool, p: &str| direct_target(ip, 7777, from_header, peer(p));
        assert_eq!(ok("203.0.113.7", true, "127.0.0.1"), Ok("203.0.113.7:7777".parse().unwrap()));
        assert_eq!(ok("::ffff:203.0.113.7", false, "203.0.113.7"), Ok("203.0.113.7:7777".parse().unwrap()), "mapped v6 is folded");
        assert_eq!(ok("2001:db8::1", false, "2001:db8::1"), Ok("[2001:db8::1]:7777".parse().unwrap()));
        assert_eq!(ok("0.0.0.0", false, "0.0.0.0"), Err(Refusal::Unspecified));
        assert_eq!(ok("::", false, "::"), Err(Refusal::Unspecified));
        assert_eq!(ok("224.0.0.1", false, "224.0.0.1"), Err(Refusal::Multicast));
        assert_eq!(ok("ff02::1", false, "ff02::1"), Err(Refusal::Multicast));
        assert_eq!(ok("255.255.255.255", false, "255.255.255.255"), Err(Refusal::Broadcast));
        assert_eq!(ok("not an address", false, "203.0.113.7"), Err(Refusal::Unparsable));
        assert_eq!(direct_target("203.0.113.7", 80, false, peer("203.0.113.7")), Err(Refusal::BadPort));
        assert_eq!(direct_target("203.0.113.7", 70000, false, peer("203.0.113.7")), Err(Refusal::BadPort));
    }

    #[test]
    fn a_private_target_is_probed_only_when_the_peer_itself_was_that_address() {
        for ip in [
            "10.1.2.3", "172.16.0.1", "192.168.1.9", "100.64.0.1", "100.127.255.1", "127.0.0.1", "169.254.1.1",
            "::1", "fc00::1", "fd12::1", "fe80::1", "::ffff:10.0.0.1",
        ] {
            assert!(is_private(parse_ip(ip).unwrap()), "{ip} should be private");
            let p = peer(ip);
            assert!(direct_target(ip, 7777, false, p).is_ok(), "{ip}: the peer itself was refused");
            assert_eq!(direct_target(ip, 7777, true, p), Err(Refusal::PrivateFromHeader), "{ip}: a header address was probed");
            assert_eq!(
                direct_target(ip, 7777, false, peer("203.0.113.7")),
                Err(Refusal::PrivateFromHeader),
                "{ip}: another peer aimed the master at it"
            );
        }
        // The list is exactly the private ranges the arc names: the neighbours of each edge are not on it.
        for ip in [
            "100.63.255.255", "100.128.0.1", "172.15.255.255", "172.32.0.1", "192.169.0.1", "169.253.1.1",
            "169.255.1.1", "126.255.255.255", "128.0.0.1", "2001:db8::1", "fbff::1", "fe00::1", "fec0::1", "::2",
        ] {
            assert!(!is_private(parse_ip(ip).unwrap()), "{ip} should be public");
        }
    }

    #[test]
    fn a_dial_string_brackets_a_v6_literal_and_folds_a_mapped_one() {
        assert_eq!(dial_string("203.0.113.7", 7777), "203.0.113.7:7777");
        assert_eq!(dial_string("2001:db8::1", 7777), "[2001:db8::1]:7777");
        assert_eq!(dial_string("::ffff:203.0.113.7", 7777), "203.0.113.7:7777");
        assert_eq!(dial_string("unknown", 7777), "unknown:7777");
    }

    /// A listen socket's behaviour: answer a well-formed request with the golden reply.
    async fn responder(answer: bool) -> (SocketAddr, tokio::task::JoinHandle<()>) {
        let socket = UdpSocket::bind("127.0.0.1:0").await.unwrap();
        let addr = socket.local_addr().unwrap();
        let task = tokio::spawn(async move {
            let mut buf = [0u8; 1024];
            while let Ok((n, from)) = socket.recv_from(&mut buf).await {
                let ok = n == REQUEST_LEN && buf[0] == REQUEST_ID && buf[3] == 0x0d && buf[8] == 0x19;
                if ok && answer {
                    let conn_id = u32::from_le_bytes(buf[4..8].try_into().unwrap());
                    let ts = u64::from_le_bytes(buf[9..17].try_into().unwrap());
                    let _ = socket.send_to(&golden_reply(conn_id, ts), from).await;
                }
            }
        });
        (addr, task)
    }

    #[tokio::test]
    async fn a_listener_that_answers_is_reached_and_one_that_stays_silent_is_not() {
        let (up, _t1) = responder(true).await;
        assert_eq!(probe_direct(up).await, Outcome::Reached);
        let (silent, _t2) = responder(false).await;
        assert_eq!(probe_direct(silent).await, Outcome::Failed);
    }

    #[tokio::test]
    async fn a_reply_that_does_not_echo_the_request_is_no_answer() {
        // A host that answers every request with fixed values: a replayed or forged reply.
        let socket = UdpSocket::bind("127.0.0.1:0").await.unwrap();
        let addr = socket.local_addr().unwrap();
        tokio::spawn(async move {
            let mut buf = [0u8; 1024];
            while let Ok((_, from)) = socket.recv_from(&mut buf).await {
                let _ = socket.send_to(&golden_reply(1, 2), from).await;
            }
        });
        assert_eq!(probe_direct(addr).await, Outcome::Failed);
    }
}
