//! Discord's gateway: a websocket that says hello, takes the identify or the resume, answers
//! heartbeats and then sends what the test orders.

use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::{mpsc, Notify};
use tokio_websockets::{CloseCode, Message, ServerBuilder, WebSocketStream};

pub const IDENTIFY: u64 = 2;
pub const RESUME: u64 = 6;
/// The longest wait: the client library spaces two identifies five seconds apart.
const PATIENCE: Duration = Duration::from_secs(15);

pub enum Order {
    /// An event by its name, with its data.
    Event(&'static str, Value),
    Reconnect,
    InvalidSession,
    Close(u16),
}

pub struct Gateway {
    /// `ws://127.0.0.1:port`.
    pub url: String,
    orders: mpsc::UnboundedSender<Order>,
    /// The opcodes the bot sent.
    seen: Arc<Mutex<Vec<u64>>>,
    came: Arc<Notify>,
}

struct Server {
    url: String,
    seen: Arc<Mutex<Vec<u64>>>,
    came: Arc<Notify>,
    sequence: u64,
}

impl Gateway {
    pub async fn start() -> Gateway {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let url = format!("ws://{}", listener.local_addr().unwrap());
        let (orders, taken) = mpsc::unbounded_channel();
        let gateway = Gateway {
            url: url.clone(),
            orders,
            seen: Arc::default(),
            came: Arc::default(),
        };
        let server = Server {
            url,
            seen: gateway.seen.clone(),
            came: gateway.came.clone(),
            sequence: 0,
        };
        tokio::spawn(server.run(listener, taken));
        gateway
    }

    pub fn order(&self, order: Order) {
        assert!(self.orders.send(order).is_ok(), "the gateway is gone");
    }

    /// Until the bot has sent `opcode` this many times in all.
    pub async fn wait(&self, opcode: u64, times: usize) {
        let waiting = async {
            loop {
                let came = self.came.notified();
                tokio::pin!(came);
                came.as_mut().enable();
                let count = self
                    .seen
                    .lock()
                    .unwrap()
                    .iter()
                    .filter(|&&o| o == opcode)
                    .count();
                if count >= times {
                    return;
                }
                came.await;
            }
        };
        if tokio::time::timeout(PATIENCE, waiting).await.is_err() {
            panic!("the bot never sent opcode {opcode} {times} times");
        }
    }
}

impl Server {
    async fn run(mut self, listener: TcpListener, mut orders: mpsc::UnboundedReceiver<Order>) {
        while let Ok((stream, _)) = listener.accept().await {
            if let Ok((_, socket)) = ServerBuilder::new().accept(stream).await {
                self.talk(socket, &mut orders).await;
            }
        }
    }

    /// One connection, until either side ends it.
    async fn talk(
        &mut self,
        mut socket: WebSocketStream<TcpStream>,
        orders: &mut mpsc::UnboundedReceiver<Order>,
    ) {
        let hello = json!({"op": 10, "d": {"heartbeat_interval": 1000}});
        if send(&mut socket, hello).await.is_err() {
            return;
        }
        // No event goes out before the bot has identified or resumed.
        let mut ready = false;
        loop {
            tokio::select! {
                message = socket.next() => {
                    let Some(Ok(message)) = message else { return };
                    if message.is_close() {
                        let _ = socket.close().await;
                        return;
                    }
                    let frame = message.as_text().map(serde_json::from_str::<Value>);
                    let Some(Ok(frame)) = frame else { continue };
                    let Some(opcode) = frame["op"].as_u64() else { continue };
                    let answer = match opcode {
                        1 => Some(json!({"op": 11})),
                        IDENTIFY => {
                            ready = true;
                            let session = json!({
                                "v": 10,
                                "session_id": "s",
                                "resume_gateway_url": self.url,
                                "application": {"id": "1", "flags": 0},
                                "guilds": [],
                                "user": {"id": "1", "username": "bot", "discriminator": "0",
                                    "avatar": null, "bot": true, "mfa_enabled": false},
                            });
                            Some(self.dispatch("READY", session))
                        }
                        RESUME => {
                            ready = true;
                            Some(self.dispatch("RESUMED", json!({})))
                        }
                        _ => None,
                    };
                    if let Some(answer) = answer {
                        if send(&mut socket, answer).await.is_err() {
                            return;
                        }
                    }
                    self.seen.lock().unwrap().push(opcode);
                    self.came.notify_waiters();
                }
                order = orders.recv(), if ready => {
                    let Some(order) = order else { return };
                    let frame = match order {
                        Order::Event(name, data) => self.dispatch(name, data),
                        Order::Reconnect => json!({"op": 7, "d": null}),
                        Order::InvalidSession => json!({"op": 9, "d": false}),
                        Order::Close(code) => {
                            let code = CloseCode::try_from(code).unwrap();
                            let _ = socket.send(Message::close(Some(code), "")).await;
                            continue;
                        }
                    };
                    if send(&mut socket, frame).await.is_err() {
                        return;
                    }
                }
            }
        }
    }

    fn dispatch(&mut self, name: &str, data: Value) -> Value {
        self.sequence += 1;
        json!({"op": 0, "s": self.sequence, "t": name, "d": data})
    }
}

async fn send(
    socket: &mut WebSocketStream<TcpStream>,
    frame: Value,
) -> Result<(), tokio_websockets::Error> {
    socket.send(Message::text(frame.to_string())).await
}
