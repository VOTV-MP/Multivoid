# coop-server-rs: the master and the signaling relay

The two services the mod talks to outside a session: the master (the lobby list, the join, the
TURN credential) and the signaling relay (the rendezvous a joiner and a host use to reach each
other). Both are VPS infrastructure and never ship in the mod. What they are for, who owns what
and what they refuse is on `docs/master-server.md`; this file is how to build, run and change
them.

## Binaries

| bin | default port | env |
|---|---|---|
| `coop-master` | `COOP_MASTER_PORT` (10001) | `COOP_CODE_SECRET`*, `COOP_SIGNALING_TOKEN`*, `COOP_DOMAIN`*, `COOP_MASTER_NAME_ALIASES`, `COOP_MIN_LISTED_PROTO`, `COOP_BLOCKED_IDENTITIES`, `COOP_JOIN_CODE_MISS_PER_MIN` (600, 1 to 100000), `COOP_SIGNALING_URL`, `COOP_SIGNALING_QUERY_ADDR` (127.0.0.1:10002), `COOP_STUN_URI`, `COOP_TURN_RELAYS` |
| `coop-signaling` | `COOP_SIGNALING_PORT` (10000) | `COOP_SIGNALING_TOKEN`*, `COOP_SIGNALING_QUERY_PORT` (10002, 1 to 65535, bound to 127.0.0.1 only) |

Both binaries bind `COOP_BIND` (default `0.0.0.0`, every interface). A local test run sets
`127.0.0.1`: a loopback bind raises no Windows firewall dialog. An unparsable value exits 1.

`*` required: the process refuses to start (exit 1) without it. All secrets are env-only;
nothing is hardcoded, and it stays that way.

The master's names: `COOP_DOMAIN` is required and is the name its clients dial, written as a
bare host (`master.example.org` or an IPv4 literal: no scheme, path, login, port or IPv6 form; the
master refuses to start without it or on anything else). A lobby proof is signed for that name, so the `net.masters` entry a player adds
must dial the same host. `COOP_MASTER_NAME_ALIASES` is an optional comma list of other names it
answers to, never a substitute for it (an IPv4 literal, a dev host): each entry follows the same rules
bar an optional `:port`, which is stripped, and an invalid entry stops the master at start; names are
trimmed and lower-cased, and a loopback alias is dropped with a warning. `COOP_MIN_LISTED_PROTO` (default 0) is the
floor: a create from a build below it is refused, and a value that is not a decimal number
stops the master at start.

## TURN relays

`COOP_TURN_RELAYS` names the relays, comma separated, each `id|address|secret`: the id is 1 to 8 of
`a-z` and `0-9` and unique, the address is `host:port` (an IPv4 literal or a DNS name, `turn:` in front
is allowed), the secret is that coturn's `static-auth-secret` (it may hold `|`, never `,` or white space). At most 8;
the first is the default. Unset or empty is a master with no relay, said once at start. An entry that
cannot be read stops the master, named by its number.

It replaces `COOP_TURN_URI` and `COOP_TURN_SECRET`, which are no longer read: with either set and
`COOP_TURN_RELAYS` not, the master refuses to start. Rewrite the two lines as one,
`COOP_TURN_RELAYS=us|<the address in COOP_TURN_URI>|<the value of COOP_TURN_SECRET>`, and take them
out. (Both forms present is allowed while moving: the new one counts, with a warning.)

With two relays or more the challenge's answer lists them (`relays`: `id` and `addr`), and a host may
send `relay_ms` (an object, id to whole milliseconds, 0 to 2000 counts) and `relay_wish` (an id) with its
create. The lobby gets the wish if it has a number, else the least number (a tie by list order), else
the first. That one relay serves the whole lobby: the create, every renewal and every join.
Several relays need public IPv4 addresses: a host measures no other kind, so a relay named by DNS or by
a private address is not picked over one that answers.

## Build

```
cargo build --release      # -> target/release/coop-master(.exe), coop-signaling(.exe)
cargo test                 # unit tests incl. the byte-exact TURN-credential vector
```

The Linux binaries are built on the box itself: copy `Cargo.toml`, `Cargo.lock`, `.cargo/` and
`src/` there and run `cargo build --release --target x86_64-unknown-linux-musl`. TLS brought in
`ring`, whose build compiles C, so a Windows cross-build needs a musl C cross-compiler that a
stock Windows toolchain does not have; the box has `musl-tools`. One static binary per service;
no interpreter on the box to rot.

The rig builds and launches the signaling binary for its own scenarios, so a
line-protocol change is proven against the copy that ships. The browser rig uses
a synthetic lobby list as its source instead of a master, because a real master's rate
limits and per-IP caps are the wrong fixture for many synthetic rows from one address.

## The wire

- **Endpoints**: `/v1/host/challenge`, `/v1/host`, `/v1/heartbeat`, `/v1/leave`, `/v1/visibility`, `/v1/join`, `/v1/code/renew`,
  `/v1/lobbies`, `/v1/lobby`, `/v1/find`, `/v1/latest`, `/v1/thanks`, `/healthz`. The mod's side is
  `coop/net/lobby_client`, `coop/net/lobby_detail`, `coop/net/lobby_find` and `coop/net/lobby_announcer`.
- **The roster facts** (`src/lobby/roster.rs`): a create and every beat may carry the host's `day` (the
  one the game's screens show, 1 or more; 0 or absent is "not sent"), `mode`, `custom` and `cheats` (JSON bools only),
  `desc`, `names` and `players` (`n`, `s` seconds in the game, `h` for the host). Every field is the
  host's own claim, bounded and verified by nobody; nicks live in memory only. `names` fails closed: only
  an explicit `true` shows players, and a locked lobby shows none. The list row carries the numbers;
  `POST /v1/lobby` `{"id"}` serves one lobby's players and description (60 a minute per address) and
  `POST /v1/find` `{"nick"}` answers the ids of listed lobbies holding a player whose name contains the
  text (10 a minute per address, and 600 a minute for the whole master: a find scans every lobby under
  the state lock, past the budget it answers `429`).
- **A row is shown when it is `listed` and `reached`** (`src/lobby/reach.rs`, `reach_probe.rs`): the host's own
  switch AND the master's check. A create inserts the row unreached and answers at once; the host's beats say
  `started: true` once its session listens (a build that sends no `started` is counted started at its first
  beat), and the checker, one task a second, probes the due rows with no lock held: a GNS challenge to the
  Direct row's own address, never from a header into a private range, one probe in flight per address bucket
  and 64 in all. A reached row is checked every 5 minutes and three failures in a row hide it, unless five
  re-checks of reached rows failed inside a minute and no Direct check was answered in it: that is the master's
  own network down, and such failures count nothing (said once in the log). An unreached
  row is checked every 10 seconds and expires 2 minutes after its first started beat (10 minutes after its
  create for a build that never says started); a hidden row is checked and never expires unreached. The
  create and beat answers carry `reach`: `checking`, `reached`, `unreachable` or `not_registered` (the last
  two at once for a row that can never be checked: a private address from a proxy header, an unproved key). A Direct
  create naming an address and port another row holds replaces that row. A PROVED Brokered row is checked by
  its key: the master asks the relay's query port (`src/signaling_query.rs`, 127.0.0.1 only; one line
  `present gen:<64 hex>`, answered `yes` or `no`) whether the key is registered, and a relay that does not
  answer passes the row on its proof (said in the minute's log line); an unproved Brokered row is never
  checked, so never shown. Start the relay first: the master logs an error at its start when the query
  port is silent. `/v1/join` by id answers a hidden row exactly as an id nobody holds
  (`404 {"error":"lobby not found"}`), and is otherwise unaffected by the check. [?]
- **Join codes** (`src/lobby/join_code.rs`): every create is answered with `code` (8 characters of
  `23456789ABCDEFGHJKLMNPQRSTUVWXYZ`, drawn from the OS CSPRNG, unique among the live rows) and `codeTag`
  (HMAC-SHA256 under `COOP_CODE_SECRET` over the code and the host's key, 64 hex). Both go to the host alone
  and appear in no list, detail or find. A same-key create keeps its row's code; after a restart the host
  sends `{code, codeTag}` back and the master keeps the code when the tag verifies for that proved key and
  no other row holds it, else it draws a fresh one in the same answer shape. `POST /v1/code/renew`
  (`{sessionId, token}`) answers a new `code` and `codeTag` and ends the old code at once. `POST /v1/join`
  `{"code"}` takes the code in any case, with or without one dash after the fourth character, and answers as a
  join by id does, for a hidden row too (a code is a hidden row's only door). A malformed code, or a body
  naming both `lobbyId` and `code`, is `400 {"error":"bad code"}`; a code no row holds is
  `404 {"error":"no such code"}`. Two budgets, apart from `/v1/join`'s: 10 requests a minute per address
  bucket (`429 rate`), and `COOP_JOIN_CODE_MISS_PER_MIN` (default 600) codes that match nothing for the
  whole master, spent by misses only (`429 busy`, asked before the lookup). The master logs no character of
  a code; the sweeper prints a count of misses. `COOP_CODE_SECRET` is hex, at least 64 characters, and the
  master refuses to start without it; a restart with the same secret keeps every host's code, another
  secret voids them. [?]
- **The operator's lever on a name or a description**: the block is asked on every beat as well as at the
  create. To take an abusive lobby off, read its `identity` from `/v1/lobbies`, add it to
  `COOP_BLOCKED_IDENTITIES` and restart the master (the variable is read once, at start): the lobby
  leaves the list at its next beat (`403 blocked`) and the host's next announce is refused.
- **The lobby proof**: a create is two calls. `POST /v1/host/challenge` (body `{}`) answers a
  `nonce`; `POST /v1/host` then carries `nonce` and `proof`, the host's Ed25519 signature over
  `"multivoid-lobby-announce-v1" || identity || nonce || master_name` (`src/lobby_proof.rs`, the
  shared vector in `tests/vectors/lobby_proof.json`). The nonce is stateless: its expiry, random
  bytes and an HMAC (a secret drawn when the master starts) over the caller's address bucket, so
  issuing stores nothing and no flood of challenges can fill the master; only a spent nonce is
  kept, until it expires (single use; a full set, 65536 (sized to the master's memory), answers
  `503 busy` and never forgets a nonce). A restart voids
  outstanding nonces and the host asks again. The challenge has its own rate class. A build at or
  above `MIN_PROVED_PROTO` (`src/version_gate.rs`) without a valid proof is `409 proof-required`;
  a proof that is present must verify (`400 bad-proof`); a nonce that is not this master's for
  this address, or is spent or expired, is `410 nonce-expired`; a build below
  `COOP_MIN_LISTED_PROTO` is `403 build-too-old`; an identity in `COOP_BLOCKED_IDENTITIES` (comma
  list of `gen:` keys; an entry of another shape refuses the start) is `403 blocked` and never listed (asked after the proof and the floor, so only a create that proves its key, or a build that need not, learns it).
  A valid proof marks the row `proved`, and a
  proved create for a key already listed replaces that key's row (new session and token). When
  the table is full a create evicts a row the master has not reached first, then the stalest unproved row,
  then the stalest proved one; an
  unproved create is refused (`429`) when every row is proved. `/v1/lobbies` rows carry
  `identity` and `proved`. The host name a client signs is the host of its master URL, by the
  rules of `canon_host_name` (`src/common.rs`; cases in `tests/vectors/master_names.json`).
- **The thanks list**: `/v1/thanks` answers `{"text": ...}` with the file `COOP_THANKS_FILE`
  names (default `/etc/coop-thanks.txt`), a copy of `src/votv-coop/assets/thanks/thanks.txt`.
  Re-read at most every thirty seconds, capped at 64 KiB, 404 when it cannot be served whole.
  Publishing a name is copying the file to the box; nothing restarts.
- **The TURN credential**, the byte-exact spot: `username = "<unixExp>:<label>"`,
  `password = base64(HMAC-SHA1(secret, username))` with the secret of the lobby's relay, two `?transport` URIs, and a `ttl` per
  holder (`src/ice.rs`): 120 s for a joiner, 600 s for a host, whose heartbeat reports the one it
  holds and is answered with a new one once the master's record is half spent. Unit-tested against
  a fixed reference vector; a mismatch breaks coturn auth silently.
- **Signaling**: a `<token> <identity>` greeting, then `<dest> <hex>` relay lines; pre-auth and
  authed pools; per-IP caps; a duplicate identity evicts the older connection. The registration
  challenge (a peer proves its key before it may be addressed) is drilled against a live relay,
  locally against a built relay, or with `--remote` against the live one.

## Security posture

Rightmost `X-Forwarded-For` from a loopback proxy only, so the rate-limit and target address
cannot be spoofed; constant-time token compare; an opaque `lobbyId` against a secret `sessionId`;
control-character strip and codepoint clamp on every string; per-(address, class) sliding-window
rate limits (the table of them holds 50000 keys and, full, forgets the least recently seen rather
than refuse a new address; `GET /v1/lobbies` has its own class, 240 per minute); a global LRU and per-address lobby caps; a `LOBBY_TTL` sweep; bounded header and
body; connection admission at accept (`admission.rs`: a total and a per-address cap, taken before
the TLS handshake) under one deadline that covers the handshake and every read before the
answer, or on the relay before registration; a relay destination's queue is capped in bytes;
an address past `COOP_CONNECT_FLOOD_MAX` connects (default 20, at most 40, 0 is off) inside ten seconds is
ignored for a minute, and `COOP_CONNECT_FLOOD_EXCLUDE` (comma-separated addresses) is never limited.

## Design notes

- Multi-thread tokio with a single `Mutex<MasterState>` on the master; one task owns the socket
  in the relay. No lock is ever held across an await.
- Evicting a duplicate identity drops the peer's relay `Sender`, which closes the channel and
  shuts the old socket down at once; nothing waits on the OS to unwedge a stale reader.
- A bounded per-destination channel with drop-on-full: a slow destination can never
  head-of-line-block a sender, and memory per destination is hard-bounded at 64 KiB, so every
  destination together fits the unit's memory cap.
- Typed JSON through serde replaces hand-rolled key validation.
- `COOP_LATEST_GAMES` (the newest release per game version, `<game>:<build>:<tag>,...`) and
  `COOP_LATEST_URL` in the master's environment name the builds for the update check, which is
  informational and never a gate; the release ritual writes the list from the release ledger.
  `LOBBY_TTL` sits beside `LATEST_URL` in the source.
