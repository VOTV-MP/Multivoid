//! The master's side of the signaling relay's query port: whether a Brokered host's key is registered
//! with the relay right now (`signaling_query`, the other end).
//!
//! A Brokered row has no address to probe, and the relay admits a key only after an Ed25519 proof of it, so
//! "present" is the one fact that says its host is up and holds the key the row names. The relay is on the
//! master's own box (the query port binds 127.0.0.1), and when it does not answer the master does not guess
//! the host dead: failing closed would empty the list of every Automatic lobby whenever the relay restarts.
//! A proved row then passes on its proof (`Outcome::PassedOnProof`), and the checker's minute line says so.

use super::reach::Outcome;
use crate::common::{identity_shape_ok, log, SIGNALING_QUERY_PORT_DEFAULT};
use std::net::SocketAddr;
use std::time::Duration;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::time::timeout;

/// The connect, the write and the read each get this long.
const STEP: Duration = Duration::from_secs(2);
// `yes\n` and `no\n` are the only answers; anything longer is not one.
const ANSWER_MAX: usize = 8;

/// What the relay said about a key.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Answer {
    Present,
    Absent,
    /// No connection, no answer in time, a close, or something that is not `yes` or `no`.
    Silent,
}

/// The address of the relay's query port: `spec` (`COOP_SIGNALING_QUERY_ADDR`), or the default beside the
/// relay on this box when it is empty.
pub fn query_addr(spec: &str) -> Result<SocketAddr, String> {
    let spec = spec.trim();
    if spec.is_empty() {
        return Ok(SocketAddr::from(([127, 0, 0, 1], SIGNALING_QUERY_PORT_DEFAULT)));
    }
    spec.parse().map_err(|_| format!("COOP_SIGNALING_QUERY_ADDR '{spec}' is not an address and port (host:port)"))
}

/// Read an answer: `yes\n` or `no\n` exactly. Bounds-checked; nothing a peer sends can panic it.
pub fn parse_answer(bytes: &[u8]) -> Answer {
    match bytes {
        b"yes\n" => Answer::Present,
        b"no\n" => Answer::Absent,
        _ => Answer::Silent,
    }
}

/// Ask the relay at `addr` whether `identity` is registered.
pub async fn ask(addr: SocketAddr, identity: &str) -> Answer {
    if !identity_shape_ok(identity) {
        return Answer::Silent; // nothing the relay would answer: never sent
    }
    let Ok(Ok(mut stream)) = timeout(STEP, TcpStream::connect(addr)).await else { return Answer::Silent };
    if !matches!(timeout(STEP, stream.write_all(format!("present {identity}\n").as_bytes())).await, Ok(Ok(()))) {
        return Answer::Silent;
    }
    let mut buf = [0u8; ANSWER_MAX + 1];
    let mut have = 0usize;
    // Until the relay closes, the line ends, or it has said more than an answer can hold.
    let read = timeout(STEP, async {
        while have < buf.len() {
            match stream.read(&mut buf[have..]).await {
                Ok(0) | Err(_) => break,
                Ok(n) => have += n,
            }
            if buf[..have].contains(&b'\n') {
                break;
            }
        }
    })
    .await;
    match read {
        Ok(()) if have <= ANSWER_MAX => parse_answer(&buf[..have]),
        _ => Answer::Silent,
    }
}

/// The check of a Brokered row's key: present is reached, absent is a failure, and a relay that does not
/// answer passes a proved row on its proof. Only proved rows are asked (the caller's target rule): an
/// unproved identity names no key anyone has shown they hold.
pub async fn probe_brokered(addr: SocketAddr, identity: &str) -> Outcome {
    match ask(addr, identity).await {
        Answer::Present => Outcome::Reached,
        Answer::Absent => Outcome::Failed,
        Answer::Silent => Outcome::PassedOnProof,
    }
}

/// At the master's start: a relay whose query port is silent is an error to read in the log, since the
/// master then passes every Brokered row on its proof. The deploy starts the relay first.
pub async fn check_at_start(addr: SocketAddr) {
    if port_is_silent(addr).await {
        log(&format!(
            "ERROR: reach: the signaling query port {addr} does not answer -- Brokered rows pass on proof until it does"
        ));
    }
}

/// Whether the relay's query port gives no answer at all. A key no client holds is asked: the relay
/// answers `no`, and any answer proves the port is up.
pub async fn port_is_silent(addr: SocketAddr) -> bool {
    let none = format!("gen:{}", "0".repeat(64));
    ask(addr, &none).await == Answer::Silent
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::net::TcpListener;

    fn key(n: u8) -> String {
        format!("gen:{}", format!("{n:02x}").repeat(32))
    }

    /// A one-shot fake relay: reads the request line and writes `reply` (nothing for None), then closes.
    async fn relay(reply: Option<&'static [u8]>) -> (SocketAddr, tokio::task::JoinHandle<Vec<u8>>) {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        let task = tokio::spawn(async move {
            let (mut s, _) = listener.accept().await.unwrap();
            let mut got = vec![0u8; 256];
            let n = s.read(&mut got).await.unwrap();
            got.truncate(n);
            if let Some(reply) = reply {
                let _ = s.write_all(reply).await;
            }
            got
        });
        (addr, task)
    }

    #[test]
    fn the_address_defaults_beside_the_relay_and_a_bad_one_is_named() {
        assert_eq!(query_addr("").unwrap(), "127.0.0.1:10002".parse().unwrap());
        assert_eq!(query_addr(" 127.0.0.1:12345 ").unwrap(), "127.0.0.1:12345".parse().unwrap());
        assert!(query_addr("localhost").unwrap_err().contains("COOP_SIGNALING_QUERY_ADDR"));
        assert!(query_addr("127.0.0.1").is_err());
    }

    #[test]
    fn only_yes_and_no_are_answers() {
        assert_eq!(parse_answer(b"yes\n"), Answer::Present);
        assert_eq!(parse_answer(b"no\n"), Answer::Absent);
        for junk in [&b""[..], b"yes", b"no", b"YES\n", b"yes\r\n", b"maybe\n", b"yes\nno\n", b"\xff\xfe\n", &[b'y'; 64]] {
            assert_eq!(parse_answer(junk), Answer::Silent, "{junk:?} was taken as an answer");
        }
    }

    #[tokio::test]
    async fn the_request_is_one_line_and_the_answers_map_to_outcomes() {
        let (addr, relay_task) = relay(Some(b"yes\n")).await;
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::Reached);
        assert_eq!(relay_task.await.unwrap(), format!("present {}\n", key(1)).into_bytes());
        let (addr, _t) = relay(Some(b"no\n")).await;
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::Failed);
    }

    #[tokio::test]
    async fn a_relay_that_is_silent_garbles_or_is_not_there_passes_the_row_on_its_proof() {
        let (addr, _a) = relay(None).await; // reads the request, closes with no answer
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::PassedOnProof);
        let (addr, _b) = relay(Some(b"garbage that is far longer than an answer can be\n")).await;
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::PassedOnProof);
        let (addr, _c) = relay(Some(b"maybe\n")).await;
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::PassedOnProof);
        // A port nothing listens on: the connect is refused.
        let closed = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = closed.local_addr().unwrap();
        drop(closed);
        assert_eq!(probe_brokered(addr, &key(1)).await, Outcome::PassedOnProof);
        assert_eq!(ask(addr, "h0123456789abcdef").await, Answer::Silent, "a bad identity was sent");
    }

    #[tokio::test]
    async fn the_start_check_is_silent_only_for_a_port_that_gives_no_answer() {
        let (addr, _t) = relay(Some(b"no\n")).await;
        assert!(!port_is_silent(addr).await);
        let closed = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = closed.local_addr().unwrap();
        drop(closed);
        assert!(port_is_silent(addr).await);
    }
}
