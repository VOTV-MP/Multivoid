//! The signaling relay's query port: whether a key is registered right now.
//!
//! Registration into the relay's routing map already requires an Ed25519 proof of the key, so "present"
//! means "a client that holds this key is connected". The master asks it of a Brokered row's key: such a
//! row has no address a master could probe, and the relay is the one place that can say its host is up.
//!
//! The protocol is one line each way and then a close: `present gen:<64 hex>\n` (at most 128 bytes, else
//! the connection is closed unanswered) answered `yes\n` or `no\n`. The listener is bound to 127.0.0.1 by
//! the binary, so only processes on the box reach it; it holds at most as many connections at a time as the
//! master has probes in flight (`MAX_PROBES_IN_FLIGHT`) and gives each 2 seconds to send its line. A line that
//! is not exactly that request is closed unanswered: the one client is the master, which reads a close as "no
//! answer".

use crate::admission::ACCEPT_RETRY;
use crate::common::{identity_shape_ok, log, MAX_PROBES_IN_FLIGHT};
use std::sync::Arc;
use std::time::Duration;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::Semaphore;
use tokio::time::timeout;

/// The request line's length cap, newline included.
pub const MAX_REQUEST: usize = 128;
/// How long a connection has to send its line.
pub const READ_TIMEOUT: Duration = Duration::from_secs(2);

/// The identity a request line asks about, or None when the line is not exactly `present <identity>\n`.
pub fn parse_request(line: &[u8]) -> Option<&str> {
    let text = std::str::from_utf8(line).ok()?;
    let identity = text.strip_prefix("present ")?.strip_suffix('\n')?;
    identity_shape_ok(identity).then_some(identity)
}

/// Read one request line of at most `MAX_REQUEST` bytes; None on a close, an oversized line or an error.
async fn read_line(stream: &mut TcpStream) -> Option<Vec<u8>> {
    let mut line = Vec::with_capacity(96);
    let mut chunk = [0u8; MAX_REQUEST + 1];
    loop {
        // A read never takes more than one byte past the cap, so an oversized line is seen at once.
        let room = (MAX_REQUEST + 1 - line.len()).min(chunk.len());
        let n = stream.read(&mut chunk[..room]).await.ok()?;
        if n == 0 {
            return None;
        }
        line.extend_from_slice(&chunk[..n]);
        if let Some(end) = line.iter().position(|b| *b == b'\n') {
            line.truncate(end + 1);
            return (line.len() <= MAX_REQUEST).then_some(line);
        }
        if line.len() >= MAX_REQUEST {
            return None;
        }
    }
}

/// Answer one connection, then close it.
async fn serve_one(mut stream: TcpStream, lookup: &(impl Fn(&str) -> bool + Send + Sync)) {
    let Ok(Some(line)) = timeout(READ_TIMEOUT, read_line(&mut stream)).await else { return };
    let Some(identity) = parse_request(&line) else { return };
    let answer: &[u8] = if lookup(identity) { b"yes\n" } else { b"no\n" };
    let _ = stream.write_all(answer).await;
    let _ = stream.shutdown().await;
}

/// The accept loop. `lookup` says whether an identity is registered; it runs on the runtime, so it must not
/// block. A connection past `MAX_PROBES_IN_FLIGHT` is closed at accept.
pub async fn serve(listener: TcpListener, lookup: impl Fn(&str) -> bool + Send + Sync + 'static) -> ! {
    let lookup = Arc::new(lookup);
    let slots = Arc::new(Semaphore::new(MAX_PROBES_IN_FLIGHT));
    loop {
        match listener.accept().await {
            Ok((stream, _)) => {
                let Ok(slot) = Arc::clone(&slots).try_acquire_owned() else { continue };
                let lookup = Arc::clone(&lookup);
                tokio::spawn(async move {
                    let _slot = slot;
                    serve_one(stream, &*lookup).await;
                });
            }
            Err(e) => {
                log(&format!("query accept error: {e}"));
                tokio::time::sleep(ACCEPT_RETRY).await;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::HashSet;
    use std::net::SocketAddr;
    use tokio::net::TcpStream;

    fn key(n: u8) -> String {
        format!("gen:{}", format!("{n:02x}").repeat(32))
    }

    async fn up(present: Vec<String>) -> SocketAddr {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        let set: HashSet<String> = present.into_iter().collect();
        tokio::spawn(serve(listener, move |id| set.contains(id)));
        addr
    }

    /// Send `request` and read until the server closes: what came back.
    async fn ask(addr: SocketAddr, request: &[u8]) -> Vec<u8> {
        let mut s = TcpStream::connect(addr).await.unwrap();
        s.write_all(request).await.unwrap();
        let mut out = Vec::new();
        let _ = tokio::time::timeout(Duration::from_secs(5), s.read_to_end(&mut out)).await;
        out
    }

    #[test]
    fn a_request_is_exactly_present_and_a_key_identity() {
        let id = key(7);
        assert_eq!(parse_request(format!("present {id}\n").as_bytes()), Some(id.as_str()));
        for bad in [
            format!("present {id}"),
            format!("present {id}\r\n"),
            format!("present  {id}\n"),
            format!("Present {id}\n"),
            format!("present {id} x\n"),
            format!("present {}\n", id.to_uppercase()),
            "present h0123456789abcdef\n".to_string(),
            "present \n".to_string(),
            "\n".to_string(),
        ] {
            assert_eq!(parse_request(bad.as_bytes()), None, "{bad:?} was accepted");
        }
        assert_eq!(parse_request(&[0xff, 0xfe, b'\n']), None);
    }

    #[tokio::test]
    async fn a_registered_key_is_yes_and_an_absent_one_is_no() {
        let addr = up(vec![key(1)]).await;
        assert_eq!(ask(addr, format!("present {}\n", key(1)).as_bytes()).await, b"yes\n");
        assert_eq!(ask(addr, format!("present {}\n", key(2)).as_bytes()).await, b"no\n");
    }

    #[tokio::test]
    async fn a_line_that_is_not_the_request_is_closed_unanswered() {
        let addr = up(vec![key(1)]).await;
        assert_eq!(ask(addr, b"hello\n").await, b"");
        assert_eq!(ask(addr, format!("present {}", key(1)).as_bytes()).await, b"", "no newline, then the close");
        // 128 bytes with no newline, and 128 bytes of valid-looking text past the cap.
        assert_eq!(ask(addr, &[b'a'; 128]).await, b"");
        let mut long = format!("present {}", key(1)).into_bytes();
        long.resize(MAX_REQUEST + 1, b' ');
        long.push(b'\n');
        assert_eq!(ask(addr, &long).await, b"", "a line past the cap was answered");
        // The server is still serving afterwards.
        assert_eq!(ask(addr, format!("present {}\n", key(1)).as_bytes()).await, b"yes\n");
    }

    #[tokio::test]
    async fn a_client_that_sends_nothing_is_dropped_at_the_read_timeout() {
        let addr = up(vec![]).await;
        let mut idle = TcpStream::connect(addr).await.unwrap();
        let started = tokio::time::Instant::now();
        let mut buf = [0u8; 1];
        let read = tokio::time::timeout(Duration::from_secs(5), idle.read(&mut buf)).await;
        assert!(matches!(read, Ok(Ok(0)) | Ok(Err(_))), "an idle client was held past the timeout");
        assert!(started.elapsed() >= READ_TIMEOUT - Duration::from_millis(100), "dropped before its time");
    }

    #[tokio::test]
    async fn sixty_four_connections_are_served_at_a_time_and_one_more_is_closed() {
        let addr = up(vec![key(1)]).await;
        let mut held = Vec::new();
        for _ in 0..MAX_PROBES_IN_FLIGHT {
            held.push(TcpStream::connect(addr).await.unwrap());
        }
        // Let the accept loop take all of them before one more arrives.
        tokio::time::sleep(Duration::from_millis(200)).await;
        let mut extra = TcpStream::connect(addr).await.unwrap();
        let mut buf = [0u8; 1];
        let closed = tokio::time::timeout(Duration::from_millis(1000), extra.read(&mut buf)).await;
        assert!(matches!(closed, Ok(Ok(0)) | Ok(Err(_))), "a connection past the cap was held");
        // A held one still gets its answer, and its slot comes back for the next.
        let first = held.remove(0);
        let mut first = first;
        first.write_all(format!("present {}\n", key(1)).as_bytes()).await.unwrap();
        let mut out = Vec::new();
        first.read_to_end(&mut out).await.unwrap();
        assert_eq!(out, b"yes\n");
        tokio::time::sleep(Duration::from_millis(100)).await;
        assert_eq!(ask(addr, format!("present {}\n", key(1)).as_bytes()).await, b"yes\n", "the freed slot stayed taken");
    }
}
