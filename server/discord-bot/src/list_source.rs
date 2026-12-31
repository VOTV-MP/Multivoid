//! The GET of the public list, only when somebody asks: one request at a time, and its result,
//! good or bad, shared by everybody who asks within the next seconds.

use crate::clock::Clock;
use crate::games::{self, Game};
use http_body_util::{BodyExt, Empty, LengthLimitError, Limited};
use hyper::body::{Body, Bytes};
use hyper::{header, Request, Response, Uri};
use hyper_rustls::{HttpsConnector, HttpsConnectorBuilder};
use hyper_util::client::legacy::connect::HttpConnector;
use hyper_util::client::legacy::Client;
use hyper_util::rt::TokioExecutor;
use rustls::crypto::CryptoProvider;
use std::fmt;
use std::future::Future;
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::Mutex;

/// The whole request: connecting, the head and the body. Long, since the asker has been told
/// "thinking" already and the list server can take several seconds.
const TIMEOUT: Duration = Duration::from_secs(8);
/// A longer answer is not read to its end.
const BODY_MAX: usize = 1024 * 1024;
const KEEP: Duration = Duration::from_secs(10);

/// Why there is no list, in the bot's own words: nothing of an answer or of a library's error
/// is ever printed.
#[derive(Debug, PartialEq)]
enum Failure {
    Unreached,
    TimedOut,
    Status(u16),
    TooLong,
    CutShort,
    NotAList,
}

impl fmt::Display for Failure {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Failure::Unreached => f.write_str("not reached"),
            Failure::TimedOut => f.write_str("no answer in time"),
            Failure::Status(status) => write!(f, "status {status}"),
            Failure::TooLong => f.write_str("the answer is too long"),
            Failure::CutShort => f.write_str("the answer broke off"),
            Failure::NotAList => f.write_str("the answer is not a list"),
        }
    }
}

/// What the last request gave, for as long as it is kept.
struct Kept<T> {
    clock: Clock,
    keep: Duration,
    /// Held across the request, so whoever asks meanwhile waits for that one.
    last: Mutex<Option<(Instant, Option<T>)>>,
}

impl<T: Clone> Kept<T> {
    fn new(keep: Duration, clock: Clock) -> Self {
        Kept {
            clock,
            keep,
            last: Mutex::new(None),
        }
    }

    async fn get<F: Future<Output = Option<T>>>(&self, fetch: impl FnOnce() -> F) -> Option<T> {
        let mut last = self.last.lock().await;
        if let Some((at, value)) = last.as_ref() {
            if self.clock.now().saturating_duration_since(*at) < self.keep {
                return value.clone();
            }
        }
        let value = fetch().await;
        *last = Some((self.clock.now(), value.clone()));
        value
    }
}

pub struct ListSource {
    client: Client<HttpsConnector<HttpConnector>, Empty<Bytes>>,
    url: Uri,
    kept: Kept<Arc<Vec<Game>>>,
}

impl ListSource {
    /// `plain` lets the address be plain HTTP, which only a stand-in for the list server is.
    /// `None` when the process has no crypto provider installed, or one that cannot do TLS.
    pub fn new(url: Uri, clock: Clock, plain: bool) -> Option<Self> {
        let provider = CryptoProvider::get_default()?.clone();
        let roots = HttpsConnectorBuilder::new()
            .with_provider_and_webpki_roots(provider)
            .ok()?;
        let scheme = if plain {
            roots.https_or_http()
        } else {
            roots.https_only()
        };
        let https = scheme.enable_http1().build();
        // No redirect is followed: this client has no such thing.
        let client = Client::builder(TokioExecutor::new()).build(https);
        Some(ListSource {
            client,
            url,
            kept: Kept::new(KEEP, clock),
        })
    }

    /// The open games, or `None` when the list server did not give a list.
    pub async fn list(&self) -> Option<Arc<Vec<Game>>> {
        self.kept
            .get(|| async {
                let answer = tokio::time::timeout(TIMEOUT, self.fetch()).await;
                match answer.unwrap_or(Err(Failure::TimedOut)) {
                    Ok(games) => Some(Arc::new(games)),
                    Err(failure) => {
                        eprintln!("PelBot: the list: {failure}");
                        None
                    }
                }
            })
            .await
    }

    async fn fetch(&self) -> Result<Vec<Game>, Failure> {
        let request = Request::get(self.url.clone())
            .header(header::ACCEPT, "application/json")
            .header(
                header::USER_AGENT,
                concat!("coop-discord-bot/", env!("CARGO_PKG_VERSION")),
            )
            .body(Empty::new())
            .map_err(|_| Failure::Unreached)?;
        let response = self
            .client
            .request(request)
            .await
            .map_err(|_| Failure::Unreached)?;
        read(response).await
    }
}

/// The games of a response: a 200 whose body is within the bound and is a list.
async fn read<B>(response: Response<B>) -> Result<Vec<Game>, Failure>
where
    B: Body<Data = Bytes>,
    B::Error: Into<Box<dyn std::error::Error + Send + Sync>>,
{
    let status = response.status().as_u16();
    if status != 200 {
        return Err(Failure::Status(status));
    }
    let body = Limited::new(response.into_body(), BODY_MAX)
        .collect()
        .await
        .map_err(|e| {
            if e.is::<LengthLimitError>() {
                Failure::TooLong
            } else {
                Failure::CutShort
            }
        })?;
    games::parse(&body.to_bytes()).ok_or(Failure::NotAList)
}

#[cfg(test)]
mod tests {
    use super::{read, Failure, Kept, BODY_MAX};
    use crate::clock::Clock;
    use http_body_util::Full;
    use hyper::body::Bytes;
    use hyper::Response;
    use std::cell::Cell;
    use std::time::Duration;

    async fn read_of(status: u16, body: impl Into<Bytes>) -> Result<usize, Failure> {
        let response = Response::builder()
            .status(status)
            .body(Full::new(body.into()))
            .unwrap();
        read(response).await.map(|games| games.len())
    }

    #[tokio::test(flavor = "current_thread")]
    async fn what_counts_as_an_answer() {
        let list = r#"{"lobbies":[{"name":"a","players_cur":1,"players_max":4,"locked":false}]}"#;
        assert_eq!(read_of(200, list).await, Ok(1));
        assert_eq!(read_of(429, list).await, Err(Failure::Status(429)));
        assert_eq!(read_of(302, "").await, Err(Failure::Status(302)));
        assert_eq!(read_of(200, "{}").await, Err(Failure::NotAList));
        let padded = format!(r#"{{"lobbies":[],"x":"{}"}}"#, "a".repeat(BODY_MAX));
        assert_eq!(read_of(200, padded).await, Err(Failure::TooLong));
    }

    #[tokio::test(flavor = "current_thread")]
    async fn one_request_is_shared_while_kept_good_or_bad() {
        let requests = Cell::new(0);
        for result in [Some(7), None] {
            let kept: Kept<u32> = Kept::new(Duration::from_secs(600), Clock::default());
            let fetch = || async {
                requests.set(requests.get() + 1);
                tokio::task::yield_now().await;
                result
            };
            requests.set(0);
            let (a, b) = tokio::join!(kept.get(fetch), kept.get(fetch));
            assert_eq!((a, b, kept.get(fetch).await), (result, result, result));
            assert_eq!(requests.get(), 1, "{result:?}");
        }
    }

    #[tokio::test(flavor = "current_thread")]
    async fn a_result_past_its_time_is_asked_again() {
        let kept: Kept<u32> = Kept::new(Duration::ZERO, Clock::default());
        assert_eq!(kept.get(|| async { Some(1) }).await, Some(1));
        assert_eq!(kept.get(|| async { Some(2) }).await, Some(2));
    }
}
