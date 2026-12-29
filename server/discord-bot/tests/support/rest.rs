//! Discord's REST side and the list server in one small HTTP server: it records each call and
//! answers as they do.

use super::payload::HOME;
use serde_json::{json, Value};
use std::collections::HashMap;
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::Duration;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::Notify;

/// How long a wait for a call lasts before the test is given up.
const PATIENCE: Duration = Duration::from_secs(15);

#[derive(Clone)]
pub struct Call {
    pub method: String,
    /// Without the query.
    pub path: String,
    pub body: Value,
    /// Files sent with it.
    pub files: usize,
}

/// What the list server does when asked.
#[derive(Default)]
pub enum List {
    #[default]
    Empty,
    Games(Value),
    Slow(Value),
    Broken,
    /// Takes the question and says nothing.
    Silent,
}

#[derive(Default)]
pub struct World {
    pub calls: Vec<Call>,
    pub list: List,
    /// The next question about the application is refused by a global limit.
    pub limit_once: bool,
    /// Calls whose path has one of these in it get a 429 that names no limit at all.
    pub limited: Vec<String>,
    /// The token is no good.
    pub refuse_token: bool,
    /// A room the bot may not write in.
    pub closed_room: Option<u64>,
    /// A room where the bot may write but not attach a file.
    pub no_files_room: Option<u64>,
    /// What each room holds, newest first, as Discord lists it.
    pub rooms: HashMap<u64, Vec<Value>>,
    /// The room Discord will not show.
    pub hidden_room: Option<u64>,
    /// Each server's commands, as written.
    commands: HashMap<String, Value>,
}

struct Reply {
    status: u16,
    headers: &'static str,
    body: String,
    after: Duration,
    never: bool,
}

fn reply(status: u16, body: Value) -> Reply {
    Reply {
        status,
        headers: "",
        body: body.to_string(),
        after: Duration::ZERO,
        never: false,
    }
}

impl World {
    fn answer(&mut self, call: &Call) -> Reply {
        let parts: Vec<&str> = call.path.trim_start_matches('/').split('/').collect();
        if self
            .limited
            .iter()
            .any(|part| call.path.contains(part.as_str()))
        {
            return reply(429, json!({"message": "You are being rate limited."}));
        }
        match (call.method.as_str(), parts.as_slice()) {
            ("GET", ["v1", "lobbies"]) => self.lobbies(),
            ("GET", ["api", "v10", "applications", "@me"]) => self.application(),
            (method, ["api", "v10", "applications", _, "guilds", guild, "commands"]) => {
                if method == "PUT" {
                    let held = kept(&call.body, guild);
                    self.commands.insert((*guild).to_string(), held);
                }
                let held = self.commands.get(*guild).cloned();
                reply(200, held.unwrap_or_else(|| json!([])))
            }
            ("GET", ["api", "v10", "channels", room, ..])
                if self.hidden_room.is_some_and(|r| r.to_string() == *room) =>
            {
                reply(403, json!({"code": 50001, "message": "Missing Access"}))
            }
            ("GET", ["api", "v10", "channels", room]) => reply(
                200,
                json!({"id": room, "type": 0, "guild_id": HOME.to_string()}),
            ),
            ("GET", ["api", "v10", "channels", room, "messages"]) => {
                let held = room
                    .parse()
                    .ok()
                    .and_then(|room: u64| self.rooms.get(&room));
                reply(200, json!(held.cloned().unwrap_or_default()))
            }
            ("POST", ["api", "v10", "channels", room, "messages"]) => {
                let is = |held: Option<u64>| held.map(|r| r.to_string()).as_deref() == Some(*room);
                if is(self.closed_room) || (call.files > 0 && is(self.no_files_room)) {
                    reply(
                        403,
                        json!({"code": 50013, "message": "Missing Permissions"}),
                    )
                } else {
                    reply(200, json!({}))
                }
            }
            ("POST", ["api", "v10", "interactions", _, _, "callback"]) => reply(204, Value::Null),
            ("PATCH", ["api", "v10", "webhooks", ..]) => reply(200, json!({})),
            _ => reply(404, json!({"code": 0, "message": "404: Not Found"})),
        }
    }

    fn lobbies(&self) -> Reply {
        let list = |games: &Value| reply(200, json!({ "lobbies": games }));
        match &self.list {
            List::Empty => list(&json!([])),
            List::Games(games) => list(games),
            List::Slow(games) => Reply {
                after: Duration::from_millis(1500),
                ..list(games)
            },
            List::Broken => reply(500, Value::Null),
            List::Silent => Reply {
                never: true,
                ..reply(200, Value::Null)
            },
        }
    }

    fn application(&mut self) -> Reply {
        if std::mem::take(&mut self.limit_once) {
            let body = json!({"message": "You are being rate limited.", "retry_after": 1.0,
                              "global": true});
            return Reply {
                headers: "x-ratelimit-global: true\r\nretry-after: 1\r\n",
                ..reply(429, body)
            };
        }
        if self.refuse_token {
            return reply(401, json!({"code": 0, "message": "401: Unauthorized"}));
        }
        reply(
            200,
            json!({"id": "2", "name": "PelBot", "description": "", "bot_public": false,
                   "bot_require_code_grant": false, "verify_key": "k", "icon": null}),
        )
    }
}

/// Written commands as Discord gives them back: with ids of its own.
fn kept(written: &Value, guild: &str) -> Value {
    let mut held = written.clone();
    for (at, command) in held.as_array_mut().into_iter().flatten().enumerate() {
        command["id"] = json!((100 + at).to_string());
        command["application_id"] = json!("2");
        command["guild_id"] = json!(guild);
        command["version"] = json!("7");
    }
    held
}

#[derive(Clone)]
pub struct Rest {
    /// `127.0.0.1:port`.
    pub address: String,
    world: Arc<Mutex<World>>,
    came: Arc<Notify>,
}

impl Rest {
    pub async fn start() -> Rest {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let rest = Rest {
            address: listener.local_addr().unwrap().to_string(),
            world: Arc::default(),
            came: Arc::default(),
        };
        let server = rest.clone();
        tokio::spawn(async move {
            while let Ok((stream, _)) = listener.accept().await {
                tokio::spawn(serve(stream, server.clone()));
            }
        });
        rest
    }

    pub fn world(&self) -> MutexGuard<'_, World> {
        self.world.lock().unwrap()
    }

    pub fn calls(&self) -> Vec<Call> {
        self.world().calls.clone()
    }

    /// The calls so far, once `enough` is true of them.
    pub async fn wait(&self, what: &str, enough: impl Fn(&[Call]) -> bool) -> Vec<Call> {
        let waiting = async {
            loop {
                let came = self.came.notified();
                tokio::pin!(came);
                came.as_mut().enable();
                let calls = self.calls();
                if enough(&calls) {
                    return calls;
                }
                came.await;
            }
        };
        match tokio::time::timeout(PATIENCE, waiting).await {
            Ok(calls) => calls,
            Err(_) => panic!("never came: {what}"),
        }
    }
}

/// A body's JSON and how many files came with it: with files it is a form.
fn read_body(raw: &[u8]) -> (Value, usize) {
    if let Ok(body) = serde_json::from_slice(raw) {
        return (body, 0);
    }
    let text = String::from_utf8_lossy(raw);
    let files = text.matches("name=\"files[").count();
    let json = text
        .split_once("name=\"payload_json\"")
        .and_then(|(_, rest)| rest.split_once("\r\n\r\n"))
        .and_then(|(_, rest)| rest.split_once("\r\n--"));
    let body = json.and_then(|(json, _)| serde_json::from_str(json).ok());
    (body.unwrap_or_default(), files)
}

async fn serve(mut stream: TcpStream, rest: Rest) {
    let mut held: Vec<u8> = Vec::new();
    loop {
        let head_end = loop {
            if let Some(at) = held.windows(4).position(|w| w == b"\r\n\r\n") {
                break at + 4;
            }
            if stream.read_buf(&mut held).await.unwrap_or(0) == 0 {
                return;
            }
        };
        let head = String::from_utf8_lossy(&held[..head_end]).into_owned();
        let mut first = head.split(' ');
        let method = first.next().unwrap_or_default().to_string();
        let target = first.next().unwrap_or_default();
        let path = target.split('?').next().unwrap_or_default().to_string();
        let length = head
            .lines()
            .filter_map(|line| line.split_once(':'))
            .find(|(name, _)| name.eq_ignore_ascii_case("content-length"))
            .and_then(|(_, value)| value.trim().parse::<usize>().ok())
            .unwrap_or(0);
        while held.len() < head_end + length {
            if stream.read_buf(&mut held).await.unwrap_or(0) == 0 {
                return;
            }
        }
        let (body, files) = read_body(&held[head_end..head_end + length]);
        held.drain(..head_end + length);

        let call = Call {
            method,
            path,
            body,
            files,
        };
        let reply = {
            let mut world = rest.world();
            let reply = world.answer(&call);
            world.calls.push(call);
            reply
        };
        rest.came.notify_waiters();
        if reply.never {
            std::future::pending::<()>().await;
        }
        tokio::time::sleep(reply.after).await;
        let length = if reply.status == 204 {
            0
        } else {
            reply.body.len()
        };
        let text = format!(
            "HTTP/1.1 {} X\r\ncontent-type: application/json\r\ncontent-length: {length}\r\n{}\r\n{}",
            reply.status,
            reply.headers,
            &reply.body[..length]
        );
        if stream.write_all(text.as_bytes()).await.is_err() {
            return;
        }
    }
}
