//! The whole bot, run against a false Discord and a false list server on 127.0.0.1.
//!
//! Each test runs its bot in a child copy of this test program, so that everything the bot
//! prints can be read, the token looked for in it, and the status it ends with seen.

mod support;

use coop_discord_bot::settings::{self, Settings};
use coop_discord_bot::{install_crypto, run, stop, texts, Clock, Endpoints, Fatal, StandIn};
use serde_json::{json, Value};
use std::future::Future;
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::time::Duration;
use support::gateway::{Gateway, Order, IDENTIFY, RESUME};
use support::payload::{
    as_a_reply, by_bot, by_webhook, elsewhere, holding, in_a_locked_thread, message, slash, tap,
    without_the_right,
};
use support::rest::{Call, List, Rest};

const CHILD: &str = "FALSE_DISCORD_CHILD";
const TOKEN: &str = "not-a-real.token_for_the_test";
/// How long nothing has to happen for it to count as not happening.
const QUIET_FOR: Duration = Duration::from_millis(500);

const ROOM: u64 = 20;
const RUSSIAN: u64 = 21;
const QUIET: u64 = 22;
const CLOSED: u64 = 23;
const FAQ: u64 = 25;
const SKIN_ANSWERS: &str = "### How do I change my skin?\nOpen Skins.\n### Как сменить скин?\n\
                            Есть экран «Скины».";
const STAFF: u64 = 30;
const TRIAL: u64 = 40;
const NOTICE: u64 = 99;
/// Discord tells every message sent here to wait.
const LIMITED: u64 = 24;

/// Runs `body` in a child process and returns once it ended with `status`, having checked that
/// it printed the bot's lines and never a token, what somebody wrote or a game's name.
fn in_child<F: Future<Output = ()>>(test: &str, status: i32, body: impl FnOnce() -> F) {
    if std::env::var_os(CHILD).is_some() {
        install_crypto().unwrap();
        let runtime = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .unwrap();
        runtime.block_on(body());
        return;
    }
    let child = Command::new(std::env::current_exe().unwrap())
        .args([test, "--exact", "--nocapture"])
        .env(CHILD, "1")
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    let scratch = state_dir(child.id());
    let output = child.wait_with_output().unwrap();
    let _ = std::fs::remove_dir_all(scratch);
    let printed = [output.stdout, output.stderr].concat();
    let printed = String::from_utf8_lossy(&printed);
    assert_eq!(output.status.code(), Some(status), "{printed}");
    assert!(printed.contains("PelBot: starting"), "{printed}");
    // The bot's token, an interaction's, a member's text, a lobby's name.
    for private in [TOKEN, "token-", "it crashed", "discord.gg"] {
        assert!(!printed.contains(private), "printed: {private}\n{printed}");
    }
}

/// Where the process `pid` keeps its token file and its state.
fn state_dir(pid: u32) -> PathBuf {
    std::env::temp_dir().join(format!("coop-bot-false-{pid}"))
}

/// The settings as the program would load them, with a state directory of this process's own.
fn settings() -> Settings {
    let dir = state_dir(std::process::id());
    std::fs::create_dir_all(&dir).unwrap();
    let token = dir.join("token");
    std::fs::write(&token, TOKEN).unwrap();
    let picture = dir.join("picture.jpg");
    std::fs::write(&picture, b"a picture").unwrap();
    let path = |p: PathBuf| p.to_str().unwrap().to_string();
    let pairs = [
        ("BOT_TOKEN_FILE", path(token)),
        ("STATE_DIRECTORY", path(dir)),
        ("BOT_GUILDS", "11,12".to_string()),
        ("BOT_NOTICE_ROOM", NOTICE.to_string()),
        ("BOT_QUIET_ROOMS", QUIET.to_string()),
        ("BOT_QUIET_ROLES", STAFF.to_string()),
        ("BOT_RU_ROOMS", RUSSIAN.to_string()),
        ("BOT_TRIAL_WEBHOOK", TRIAL.to_string()),
        ("BOT_AI_PICTURES", path(picture)),
        ("BOT_FAQ_ROOMS", FAQ.to_string()),
        ("BOT_QUESTION_ROOMS", format!("{ROOM},{RUSSIAN}")),
    ];
    let env = |name: &str| {
        let found = pairs.iter().find(|(n, _)| *n == name);
        found.map(|(_, value)| value.clone())
    };
    settings::load(env).unwrap()
}

/// The two false servers and the bot's clock.
struct World {
    rest: Rest,
    gateway: Gateway,
    clock: Clock,
}

impl World {
    async fn start() -> World {
        World {
            rest: Rest::start().await,
            gateway: Gateway::start().await,
            clock: Clock::default(),
        }
    }

    fn bot(&self) -> impl Future<Output = Fatal> {
        let list = format!("http://{}/v1/lobbies", self.rest.address);
        let endpoints = Endpoints {
            clock: self.clock.clone(),
            stand_in: Some(StandIn {
                gateway: self.gateway.url.clone(),
                rest: self.rest.address.clone(),
                list: list.parse().unwrap(),
            }),
        };
        run(settings(), endpoints)
    }

    fn says(&self, message: Value) {
        self.gateway.order(Order::Event("MESSAGE_CREATE", message));
    }

    fn asks(&self, interaction: Value) {
        self.gateway
            .order(Order::Event("INTERACTION_CREATE", interaction));
    }

    /// The first call to `path`, waited for.
    async fn call(&self, path: &str) -> Call {
        let found = |calls: &[Call]| calls.iter().any(|c| c.path == path);
        let calls = self.rest.wait(path, found).await;
        calls.into_iter().find(|c| c.path == path).unwrap()
    }

    /// What the interaction `id` was answered at once.
    async fn answered(&self, id: u64) -> Value {
        let path = format!("/api/v10/interactions/{id}/token-{id}/callback");
        self.call(&path).await.body
    }

    /// The text put in the place of "thinking".
    async fn completed(&self, id: u64) -> String {
        let path = format!("/api/v10/webhooks/2/token-{id}/messages/@original");
        let body = self.call(&path).await.body;
        body["content"].as_str().unwrap().to_string()
    }

    /// The text of an answer given at once, checked to be for the asker alone.
    async fn said(&self, id: u64) -> String {
        let answer = self.answered(id).await;
        assert_eq!(
            (&answer["type"], &answer["data"]["flags"]),
            (&json!(4), &json!(68))
        );
        answer["data"]["content"].as_str().unwrap().to_string()
    }

    /// The reply under message `to`, waited for.
    async fn reply(&self, to: u64) -> String {
        let under = |c: &Call| c.body["message_reference"]["message_id"] == json!(to.to_string());
        let calls = self
            .rest
            .wait("a reply", |calls| calls.iter().any(under))
            .await;
        let call = calls.iter().find(|c| under(c)).unwrap();
        assert_eq!(
            call.body["message_reference"]["fail_if_not_exists"],
            json!(false)
        );
        assert_eq!(call.body["flags"], json!(4));
        call.body["content"].as_str().unwrap().to_string()
    }

    /// How many files each reply under message `to` had, in order.
    fn files_under(&self, to: u64) -> Vec<usize> {
        let calls = self.rest.calls();
        let under = |c: &&Call| c.body["message_reference"]["message_id"] == json!(to.to_string());
        calls.iter().filter(under).map(|c| c.files).collect()
    }

    fn replied_to(&self) -> Vec<u64> {
        let calls = self.rest.calls();
        let ids = calls.iter().filter_map(|c| {
            c.body["message_reference"]["message_id"]
                .as_str()
                .and_then(|id| id.parse().ok())
        });
        let mut ids: Vec<u64> = ids.collect();
        ids.sort_unstable();
        ids
    }

    fn count(&self, method: &str, ending: &str) -> usize {
        let calls = self.rest.calls();
        let same = |c: &&Call| c.method == method && c.path.ends_with(ending);
        calls.iter().filter(same).count()
    }

    fn start_lines(&self) -> usize {
        self.count("POST", &format!("/channels/{NOTICE}/messages"))
    }
}

/// The line the bot says for a code, from the table it was built from.
fn line(code: &str, russian: bool) -> String {
    let table = include_str!("../codes.tsv");
    let row = table.lines().find(|row| row.starts_with(code)).unwrap();
    let text = row.split('\t').nth(if russian { 2 } else { 1 }).unwrap();
    format!("`{code}` {text}")
}

/// Told to wait by a global limit, registration asks again only after a minute of the bot's
/// clock: not at once, as the library would, and not sooner.
async fn told_to_wait_at_the_start(world: &World) {
    let asked = || world.count("GET", "/applications/@me");
    let first = "/api/v10/applications/@me";
    world.call(first).await;
    for turn in [0, 55] {
        world.clock.turn(turn);
        tokio::time::sleep(QUIET_FOR).await;
        assert_eq!(asked(), 1, "after {turn} s");
    }
    world.clock.turn(5);
    let again = |calls: &[Call]| calls.iter().filter(|c| c.path == first).count() == 2;
    world.rest.wait("the question asked again", again).await;
}

/// Registration writes both servers' commands and says one line.
async fn start_up(world: &World) {
    world.gateway.wait(IDENTIFY, 1).await;
    told_to_wait_at_the_start(world).await;
    let written = |calls: &[Call]| calls.iter().filter(|c| c.method == "PUT").count() >= 2;
    let calls = world.rest.wait("both servers' commands", written).await;
    for call in calls.iter().filter(|c| c.method == "PUT") {
        let names: Vec<&str> = call
            .body
            .as_array()
            .unwrap()
            .iter()
            .filter_map(|command| command["name"].as_str())
            .collect();
        assert_eq!(names, ["games", "code", "Where bugs go"]);
    }
    let line = world
        .call(&format!("/api/v10/channels/{NOTICE}/messages"))
        .await;
    let version = env!("CARGO_PKG_VERSION");
    assert_eq!(
        line.body["content"],
        json!(format!("PelBot is up, {version}"))
    );
}

async fn codes_in_messages(world: &World) {
    world.says(message(1, ROOM, 100, "MV-T01"));
    assert_eq!(world.reply(1).await, line("MV-T01", false));
    // Again within ten minutes, and everyone the bot leaves alone.
    world.says(message(2, ROOM, 101, "mv t01"));
    world.says(by_bot(message(3, ROOM, 101, "MV-T02")));
    world.says(holding(message(4, ROOM, 101, "MV-T02"), STAFF));
    world.says(message(5, QUIET, 101, "MV-T02"));
    world.says(elsewhere(message(6, ROOM, 101, "MV-T02"), 13));
    world.says(by_webhook(message(7, ROOM, 101, "MV-T02"), 41));

    world.says(message(8, ROOM, 102, "MV-J01 MV-J02 MV-J03 MV-J04"));
    let four = world.reply(8).await;
    assert_eq!(four.lines().count(), 3, "{four}");
    assert!(!four.contains("MV-J04"));
    world.says(message(9, ROOM, 103, "mv h01, mv h02, mv h03"));
    assert_eq!(world.reply(9).await.lines().count(), 3);
    world.says(message(10, RUSSIAN, 103, "MV-H04"));
    assert_eq!(world.reply(10).await, line("MV-H04", true));
    world.says(by_webhook(message(11, ROOM, 104, "MV-H05"), TRIAL));
    assert_eq!(world.reply(11).await, line("MV-H05", false));

    // Three answers a minute to one person, then silence.
    for (id, code) in (12..16).zip(["MV-H06", "MV-H07", "MV-H08", "MV-H09"]) {
        world.says(message(id, ROOM, 105, code));
    }
    world.reply(14).await;

    world.clock.turn(600);
    world.says(message(16, ROOM, 101, "MV-T01"));
    world.reply(16).await;
    tokio::time::sleep(QUIET_FOR).await;
    assert_eq!(world.replied_to(), [1, 8, 9, 10, 11, 12, 13, 14, 16]);
}

/// Whoever asks whether the mod is made with AI is told once in a room, with a picture where the
/// bot may attach one.
async fn made_with_ai(world: &World) {
    world.rest.world().no_files_room = Some(RUSSIAN);
    world.says(message(17, ROOM, 110, "is this mod made with AI?"));
    assert_eq!(world.reply(17).await, texts::AI.en);
    world.says(message(
        18,
        ROOM,
        111,
        "oh. that's over half of all commits.",
    ));
    world.says(message(19, QUIET, 112, "is this mod vibecoded?"));
    world.says(message(20, RUSSIAN, 113, "мод написан ИИ?"));
    assert_eq!(world.reply(20).await, texts::AI.ru);
    tokio::time::sleep(QUIET_FOR).await;
    let replied = world.replied_to();
    assert!(
        !replied.contains(&18) && !replied.contains(&19),
        "{replied:?}"
    );
    assert_eq!(world.files_under(1), [0], "a code gets no picture");
    assert_eq!(world.files_under(17), [1]);
    assert_eq!(world.files_under(20), [1, 0], "refused, then without it");
}

fn faq_reads(calls: &[Call]) -> usize {
    let room = format!("/api/v10/channels/{FAQ}");
    calls
        .iter()
        .filter(|c| c.method == "GET" && c.path == room)
        .count()
}

/// The FAQ is read again after `event`.
async fn faq_changes(world: &World, event: Order) {
    let before = faq_reads(&world.rest.calls());
    world.gateway.order(event);
    tokio::time::sleep(QUIET_FOR).await;
    world.clock.turn(5);
    let again = |calls: &[Call]| faq_reads(calls) == before + 1;
    world.rest.wait("the FAQ read again", again).await;
    tokio::time::sleep(QUIET_FOR).await;
}

fn in_the_faq(id: u64, text: &str) -> Value {
    message(id, FAQ, 2, text)
}

/// A question of the FAQ gets the first line of the answer and its link, both from the room as it
/// is now: a changed answer changes the reply, and a room that cannot be read changes nothing.
async fn questions_of_the_faq(world: &World) {
    // Nothing has happened in the room yet: this is what was read when the bot connected.
    world.clock.turn(5);
    let first = |calls: &[Call]| faq_reads(calls) >= 1;
    world.rest.wait("the FAQ read at the start", first).await;
    tokio::time::sleep(QUIET_FOR).await;
    let link = |id: u64| format!("<https://discord.com/channels/11/{FAQ}/{id}>");
    world.says(message(30, ROOM, 120, "how do i change my skin"));
    let expected = format!(
        "This may be in the FAQ: [How do I change my skin?]({})\nOpen Skins.",
        link(900)
    );
    assert_eq!(world.reply(30).await, expected);
    world.says(message(31, ROOM, 121, "how do i change my skin?"));
    world.says(as_a_reply(message(32, RUSSIAN, 122, "как скин поменять?")));
    world.says(message(33, RUSSIAN, 123, "как ник поменять?"));

    world.rest.world().hidden_room = Some(FAQ);
    faq_changes(
        world,
        Order::Event("MESSAGE_UPDATE", in_the_faq(900, SKIN_ANSWERS)),
    )
    .await;
    world.says(message(34, RUSSIAN, 124, "как скин поменять?"));
    let expected = format!(
        "Возможно, это есть в FAQ: [Как сменить скин?]({})\nЕсть экран «Скины».",
        link(900)
    );
    assert_eq!(world.reply(34).await, expected);

    world.rest.world().hidden_room = None;
    let name = in_the_faq(901, "### Как сменить имя?\nВ профиле.");
    world.rest.world().rooms.insert(FAQ, vec![name.clone()]);
    let gone = json!({"ids": ["900"], "channel_id": FAQ.to_string(), "guild_id": "11"});
    let one_gone = json!({"id": "900", "channel_id": FAQ.to_string(), "guild_id": "11"});
    faq_changes(world, Order::Event("MESSAGE_CREATE", name)).await;
    faq_changes(world, Order::Event("MESSAGE_DELETE", one_gone)).await;
    faq_changes(world, Order::Event("MESSAGE_DELETE_BULK", gone)).await;
    world.says(message(35, RUSSIAN, 125, "как ник поменять?"));
    let expected = format!(
        "Возможно, это есть в FAQ: [Как сменить имя?]({})\nВ профиле.",
        link(901)
    );
    assert_eq!(world.reply(35).await, expected);
    let replied = world.replied_to();
    assert!((31..34).all(|id| !replied.contains(&id)), "{replied:?}");
}

async fn bug_pointer(world: &World) {
    let crashed = || message(500, ROOM, 100, "it crashed again");
    world.asks(tap(600, 200, "ru", crashed()));
    assert_eq!(world.answered(600).await["type"], json!(5));
    assert_eq!(world.reply(500).await, texts::BUGS.en);
    assert_eq!(world.completed(600).await, texts::DONE.ru);

    world.asks(tap(601, 201, "en-US", crashed()));
    assert_eq!(world.said(601).await, texts::ALREADY.en);
    world.asks(tap(602, 201, "en-US", by_bot(message(501, ROOM, 100, "x"))));
    assert_eq!(world.said(602).await, texts::NOT_HERE.en);
    let unable = without_the_right(tap(607, 201, "en-US", message(504, ROOM, 100, "x")));
    world.asks(unable);
    assert_eq!(world.said(607).await, texts::NOT_HERE.en);
    let locked = in_a_locked_thread(tap(608, 201, "en-US", message(505, 25, 100, "x")));
    world.asks(locked);
    assert_eq!(world.said(608).await, texts::NOT_HERE.en);

    let russian = message(502, ROOM, 100, "\u{43e}\u{43f}\u{44f}\u{442}\u{44c}");
    world.asks(tap(603, 201, "en-US", russian));
    assert_eq!(world.reply(502).await, texts::BUGS.ru);
    assert_eq!(world.completed(603).await, texts::DONE.en);

    // A post Discord refuses is not held as done; the third try in a minute is too many.
    world.rest.world().closed_room = Some(CLOSED);
    for id in [604, 605] {
        world.asks(tap(id, 202, "en-US", message(503, CLOSED, 100, "x")));
        assert_eq!(world.completed(id).await, texts::CANNOT_WRITE.en);
    }
    world.asks(tap(606, 202, "en-US", message(503, CLOSED, 100, "x")));
    assert_eq!(world.said(606).await, texts::SLOW.en);
}

async fn code_command(world: &World) {
    world.asks(slash(700, 300, "en-US", "code", Some("MV-T01")));
    assert_eq!(world.said(700).await, line("MV-T01", false));
    world.asks(slash(701, 300, "ru", "code", Some("T02")));
    assert_eq!(world.said(701).await, line("MV-T02", true));
    world.asks(slash(702, 300, "ru", "code", Some("nope")));
    assert_eq!(world.said(702).await, texts::NO_CODE.ru);
    // Five commands a minute to one person.
    for id in 703..705 {
        world.asks(slash(id, 300, "en-US", "code", Some("T01")));
        world.said(id).await;
    }
    world.asks(slash(705, 300, "en-US", "code", Some("T01")));
    assert_eq!(world.said(705).await, texts::SLOW.en);
}

/// The list broken, slow and whole; the silent one was asked at the start.
async fn games(world: &World) {
    // Past the time a result is kept.
    world.clock.turn(11);
    world.rest.world().list = List::Broken;
    let before = world.count("GET", "/v1/lobbies");
    world.asks(slash(800, 400, "en-US", "games", None));
    assert_eq!(world.completed(800).await, texts::SILENT.en);
    assert_eq!(world.count("GET", "/v1/lobbies"), before + 1, "asked once");

    world.clock.turn(11);
    let lobbies = json!([{"name": "**@everyone** discord.gg/x", "players_cur": 2,
                          "players_max": 4, "locked": false}]);
    world.rest.world().list = List::Games(lobbies.clone());
    world.asks(slash(801, 400, "en-US", "games", None));
    let answer = world.completed(801).await;
    let harmless = "\u{2068}\\*\\*\\@everyone\\*\\* discord\\. gg\\/x\u{2069}";
    assert!(answer.contains(harmless), "{answer}");

    world.clock.turn(11);
    world.rest.world().list = List::Slow(lobbies);
    world.asks(slash(802, 400, "en-US", "games", None));
    assert_eq!(world.completed(802).await, answer);
}

/// The gateway asks for a reconnect, then drops the session.
async fn gateway_troubles(world: &World) {
    world.gateway.order(Order::Reconnect);
    world.gateway.wait(RESUME, 1).await;
    world.says(message(17, ROOM, 106, "MV-H10"));
    world.reply(17).await;

    world.gateway.order(Order::InvalidSession);
    world.gateway.wait(IDENTIFY, 2).await;
    world.says(message(18, ROOM, 106, "MV-H11"));
    world.reply(18).await;
}

/// A reply and an answer that are told to wait are each sent once and let go.
async fn told_to_wait_later(world: &World) {
    let post = format!("/channels/{LIMITED}/messages");
    let answer = "/interactions/950/token-950/callback";
    world.rest.world().limited = vec![post.clone(), answer.to_string()];
    world.says(message(19, LIMITED, 107, "MV-H12"));
    world.asks(slash(950, 500, "en-US", "code", Some("T01")));
    world.call(&format!("/api/v10{post}")).await;
    world.call(&format!("/api/v10{answer}")).await;
    tokio::time::sleep(QUIET_FOR).await;
    let sent = (world.count("POST", &post), world.count("POST", answer));
    assert_eq!(sent, (1, 1));
}

async fn first_life(world: &World) {
    // The silent list is asked first and waited for last: everything else goes on meanwhile.
    world.rest.world().list = List::Silent;
    world.asks(slash(900, 1, "ru", "games", None));
    let thinking = world.answered(900).await;
    assert_eq!(
        (&thinking["type"], &thinking["data"]["flags"]),
        (&json!(5), &json!(68))
    );
    world.call("/v1/lobbies").await;
    let calls = world.rest.calls();
    let at = |end: &str| calls.iter().position(|c| c.path.ends_with(end)).unwrap();
    assert!(
        at("/token-900/callback") < at("/v1/lobbies"),
        "thinking first"
    );

    start_up(world).await;
    codes_in_messages(world).await;
    made_with_ai(world).await;
    questions_of_the_faq(world).await;
    bug_pointer(world).await;
    code_command(world).await;
    assert_eq!(world.completed(900).await, texts::SILENT.ru);
    games(world).await;
    gateway_troubles(world).await;
    told_to_wait_later(world).await;
    assert_eq!(
        (world.start_lines(), world.count("PUT", "/commands")),
        (1, 2)
    );
}

/// A second start: the commands are as written and the line was just said.
async fn second_life(world: &World) {
    world.gateway.wait(IDENTIFY, 3).await;
    let read = |calls: &[Call]| {
        let second = |c: &&Call| c.method == "GET" && c.path.ends_with("/guilds/12/commands");
        calls.iter().filter(second).count() >= 2
    };
    world.rest.wait("the commands read again", read).await;
    tokio::time::sleep(QUIET_FOR).await;
    assert_eq!(
        (world.start_lines(), world.count("PUT", "/commands")),
        (1, 2)
    );
}

/// Whatever the bot wrote for people, it wrote with every mention switched off.
fn nothing_mentions(calls: &[Call]) {
    let mut checked = 0;
    for call in calls {
        let writes = call.method != "GET"
            && (call.path.ends_with("/messages")
                || call.path.ends_with("/callback")
                || call.path.ends_with("/@original"));
        if writes {
            let body = &call.body;
            let body = if body["data"].is_object() {
                &body["data"]
            } else {
                body
            };
            assert_eq!(
                body["allowed_mentions"],
                json!({"parse": []}),
                "{}",
                call.path
            );
            checked += 1;
        }
    }
    assert!(checked > 20, "{checked}");
}

#[test]
fn the_whole_bot() {
    in_child("the_whole_bot", 0, || async {
        let world = World::start().await;
        world.rest.world().limit_once = true;
        let later = in_the_faq(905, "### How do I change my skin?\nSomebody's own answer.");
        let page = vec![later, in_the_faq(900, SKIN_ANSWERS)];
        world.rest.world().rooms.insert(FAQ, page);
        tokio::select! {
            fatal = world.bot() => panic!("the bot stopped: {fatal:?}"),
            () = first_life(&world) => {}
        }
        tokio::select! {
            fatal = world.bot() => panic!("the bot stopped: {fatal:?}"),
            () = second_life(&world) => {}
        }
        nothing_mentions(&world.rest.calls());
    });
}

#[test]
fn a_refused_token_ends_it_with_78() {
    in_child("a_refused_token_ends_it_with_78", 78, || async {
        let world = World::start().await;
        world.rest.world().refuse_token = true;
        let fatal = world.bot().await;
        assert_eq!(fatal, Fatal("Discord refused the token".to_string()));
        stop(&fatal.0);
    });
}

#[test]
fn a_fatal_close_ends_it_with_78() {
    in_child("a_fatal_close_ends_it_with_78", 78, || async {
        let world = World::start().await;
        let close = async {
            world.gateway.wait(IDENTIFY, 1).await;
            world.gateway.order(Order::Close(4004));
            std::future::pending::<()>().await;
        };
        let fatal = tokio::select! {
            fatal = world.bot() => fatal,
            () = close => unreachable!(),
        };
        assert_eq!(
            fatal,
            Fatal("the gateway closed with code 4004".to_string())
        );
        stop(&fatal.0);
    });
}
