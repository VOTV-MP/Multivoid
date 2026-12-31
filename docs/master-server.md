# The master server

## Purpose

The two services that live outside the game: the master, which keeps the lobby list, brokers a
join and answers the update check, and the signaling relay, which is the rendezvous two peers
use to traverse NAT, with a TURN server as the fallback path. What they know and do not know,
how a host lists itself, how a client joins through them, and what a self-hoster runs. Nothing
here ships inside the mod.

Master server and relay (`net.online_services`, Settings > Multiplayer: Connection) is on by default. A player's game asks the
master when they open the server browser, host a game or join one through the list or a code, never at the start of the
game (`ui/server_browser_surface`). With it off the Public master, its relay and its update and thanks checks are never asked; a Custom master or an address the player typed is their
own choice and still works, and a session already running keeps its connections until it ends
(`coop/net/online_services`).

## How it works

### Two binaries

Both services are Rust, in `server/`: `coop-master` and `coop-signaling`, static
binaries configured by environment variables, with every secret in the environment and none in
the code; a binary refuses to start without its required secret. Each terminates TLS inside
itself on a second port beside its plaintext one, with a real certificate on the public host. The
shipped mod speaks TLS to the master, and a bare `host:port` in the ini means TLS; an explicit
`http://` is the deliberate downgrade for a self-hoster without a certificate. The mod's
signaling leg is still plaintext TCP.

### The master

A small HTTP JSON service. A host announces itself with the world, the player count and its
identity and gets back a session id, an opaque lobby id and a host token (it first asks for a nonce and signs it with the key its identity names, so a listed row names a host that holds the key it advertises; a build too old to sign is listed as unproved); it heartbeats every
thirty seconds with its player count, how they reach it (counted by the link it measures on each:
relayed, direct, on a LAN), whether it is listed and whether it asks for a password, can flip its listing, and leaves on stop. A
lobby that misses three heartbeats is reaped, so a killed host disappears from the browser within a
minute and a half (`coop/net/lobby_announcer`). If the master forgets a lobby -- a restart, a
lapse -- it answers the next heartbeat "unknown session", and the host announces the same game
again. A lobby is shown in the list only once the master has reached its host: a Direct host's
address answers a challenge the master sends it, and a NAT traversal host's key is registered with
the signaling relay, which the master asks (`server/src/lobby/reach.rs`); a lobby that
is not reached is not shown and expires after a few minutes; a join by id to a lobby its host
hides is answered as an unknown id. [?] A client fetches the list for its
version and, on a join, asks the master for the way to dial the host: the credentials, both
identities and the ICE configuration (`coop/net/lobby_client`). For a brokered lobby that
includes short-lived TURN credentials the master mints from the secret it shares with the game's
TURN relay, the same recipe the relay checks (`server/src/ice.rs`): a joiner's lives two minutes, spent within seconds of its
join; a host's lives ten, because the host allocates with it for every joiner its lobby takes, and
each heartbeat reports the one the host's session holds and is answered with a new one once the
master's record of it is half spent, or with the record's again when the host missed it. A master may
have several relays (`COOP_TURN_RELAYS`). One game uses one of them, for the host and every guest: with
two or more the challenge's answer lists them, the host may report how long each takes to answer it and
which one it wants, and the master picks at the create (`server/src/ice.rs`). The
master also answers the update check with the latest released pair; with no released record it
answers nothing, and the client stays silent. And it serves the thanks
list the main menu rolls ([ui.md](ui.md)): the text of one file on the box, named by
`COOP_THANKS_FILE` and re-read at most every thirty seconds, so publishing a name is moving a
file into place, with no restart. **Three answers, and only one of them is destructive.** The text
is served as 200. A file that is not there at all answers 404, the master saying it has no list,
and that is the one answer on which a client drops what this master said before and shows the copy
in its build. A file that is there but cannot be served whole this moment -- empty, oversized, not
UTF-8, unreadable -- is not a removal: the last good copy keeps being served, and if there is none
yet the answer is 503, on which the client keeps whatever it already holds. That distinction is
what makes publishing safe while players are connected. The disk is read off the runtime's threads
and outside the cache's lock, and the response body is built once per re-read window rather than
per request.

### The Public master and a Custom one

There is one official master, and a player may run one of their own; the two do not know about
each other: each box has its own lobby list, its own signaling relay and TURN relays (a master may have several), its own
secrets and its own certificate. The client has exactly two slots, both always shown as tabs above
the list: Public, the official master compiled into the build (`kOfficialMaster`), and Custom,
whose address is the ini row `net.master_custom` (empty by default; read at start). The Custom tab
with no address shows a notice naming where to set it and disables Connect and Host. The
browser shows one master's lobbies at a time, and the choice is the `net.master` row, written on
the click and read back on the next launch (`coop/net/master_slots`, `ui/server_browser_tabs`); a
remembered Custom with no address opens on Public. A test run sets the dev row
`dev.public_master_override` (`VOTVCOOP_DEV_PUBLIC_MASTER`, read only under `[dev] devkeys`) so the Public
tab answers at a fixture and no lab run reaches the production master. The Custom address is read at launch. A player far from the official master uses
a master of their own, or Join by IP with a port forwarding game, over a forwarded port or a VPN LAN such as Radmin. A lobby lives on the master it was
announced to, and everything a session needs follows from that one fact: a host announces to the
chosen master, which is then also its rendezvous and relay; the list on screen knows which master
it came from, and a join goes through that master, the password prompt included; switching tabs
drops the old list at once, since a lobby id means nothing on another master. The update check and
the thanks list come from the chosen master too, so only the master the player picked learns
their address. Every earlier release knows only the official master's address, which is why
`kOfficialMaster` keeps it.

The master never sees game traffic. Its posture is the ordinary one for a public endpoint:
per-address and per-class rate limits, a global and a per-address lobby cap, an opaque lobby id
distinct from the secret session id, control characters stripped and strings clamped, bounded
bodies and headers, and the forwarded-for header trusted only from a loopback proxy. Both services
admit a connection at accept, before its TLS handshake, into a pool with a total and a per-address
cap, and one deadline bounds the handshake and everything read before the answer (on the relay,
before registration). Each connection's memory is bounded so a full pool fits the service's
limit, and an address that makes more than 20 connects inside ten seconds is ignored for a minute
(`COOP_CONNECT_FLOOD_MAX` sets the 20, at most 40, 0 turns it off; `COOP_CONNECT_FLOOD_EXCLUDE`
lists addresses the guard never limits, the pools' caps still applying).

### Direct and brokered

A host is reachable one of two ways, chosen in Settings, Multiplayer: Connection (Connection type) and read where the session starts
(`coop/session/host_start`, the topology of its `net::Config`). Direct is a listen on a port,
reached over a LAN or a forwarded port. Either kind may be listed or not. With Master server and relay on, an unlisted
host still registers with the master, hidden, which is how it has a join code
(`coop/session/host_start`); with them off it makes no master call `[?]`. Brokered is a peer-to-peer session through NAT traversal, where the
master is the only rendezvous: the signaling relay carries the candidates and the TURN server
relays the media when no direct path opens. The two are not two transports, and neither restricts
who may connect; the boundary a host wants comes from the password and the admission challenge,
which apply to every lane.

A player's `net.ice` says what peers see of their IP (`coop/net/ice_policy.h`): `all`, the
default, offers every candidate, and `relay` only the TURN relay's, so a peer sees the relay's
IP instead. A relay-only player is refused a direct join, since a direct dial shows the host
their IP, and a brokered session with no TURN server; hosting direct still publishes the
host's IP, since a direct listen has no candidates to choose. A NAT traversal host the master does
not take falls back to a direct listen under `all` and is refused under `relay`, with the reason `[V]`. Any other value, and a
`multivoid.ini` that cannot be read (unless the environment twin `VOTVCOOP_NET_ICE` sets a valid
value, which answers first), refuse every brokered session and every direct join rather than fall
back to `all`. Each refusal is decided when the session starts, under its own code
(`MV-J28`..`MV-J30`); a host from the Host this game window is told before its world loads.

### The signaling relay

A line protocol over TCP, ported from the transport library's own example. A peer greets the
relay with the shared token and its identity, which is its own public key; the relay answers a
nonce and the peer signs it with the key its identity names, and only a proved identity is
registered. From then on every line names a destination identity and a hex payload, and the
relay forwards it with the sender's identity in front; a duplicate registration evicts the
older connection at once, and a slow destination has a bounded queue that drops rather than
blocks. The mod fails closed on a relay that never challenges it: registering unproved would
reopen exactly what the challenge closes, so a build that requires the challenge is published
only after a drill proves the deployed relay speaks it.

### Self-hosting

Run the two binaries with their environment (the signaling token, the master's own name
`COOP_DOMAIN` as a bare host, the signaling address, and `COOP_TURN_RELAYS`: each TURN server's name,
address and secret) and a TURN server that shares each secret, then add the master to
`net.master_custom` (`host:port`) with a host that is exactly that name, and pick the Custom
tab in the browser: a host signs its announce for the host of the URL it dialled, and the master
refuses a proof made for any other name (`COOP_MASTER_NAME_ALIASES` lists extra names it
answers to). `net.signaling`
names a relay only for a P2P connection made with no master at all; a lobby's own relay always
comes from its master. The rig builds and launches the signaling binary
locally for a scripted run, and serves a synthetic lobby list to the browser in place of a master.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the lobby list | the master | announced by hosts, reaped on missed heartbeats |
| a join's dialing information | the master | handed to the joiner once |
| a peer's identity | the peer | its own public key; the master relays the host's to the joiner |
| the rendezvous | the signaling relay | forwarded lines, proved registrations |
| the media when no path opens | the TURN server | credentials minted by the master |
| the game traffic | never the servers | end to end between peers |

## Wire messages

| Route | Who | Carries |
|---|---|---|
| `/v1/host/challenge` | the host | a POST with body `{}`, answered with a 64-hex `nonce` that the master can re-derive and so stores nothing for (its expiry, random bytes and an HMAC over the caller's address): single use, alive about 30 s, bound to the caller's address, counted in its own rate class; with two TURN relays or more, also `relays` (each one's `id` and `addr`, never a secret) |
| `/v1/host`, `/v1/heartbeat`, `/v1/visibility`, `/v1/leave` | the host | the announce, which carries the host's build claim (`build_sha`, `build_key`, `build_sig`, optional), the game build it runs (`game_build`, refused unless of its shape), `listed`, optionally `relay_ms` and `relay_wish` (which of the master's TURN relays the game should use; ignored when of another type), and the lobby proof (`nonce` from the challenge, `proof`: the host's signature over the tag `multivoid-lobby-announce-v1`, its identity, the nonce and the master's name); a build that signs is refused without a valid proof (`409 proof-required`), a proof that is present must verify (`400 bad-proof`), a nonce that is spent, expired, another master's or another address's is `410 nonce-expired`, a build below the master's configured floor is `403 build-too-old`, an identity the operator listed in `COOP_BLOCKED_IDENTITIES` is `403 blocked`; a valid proof marks the row proved, and a proved announce for a key already listed replaces that row; the keepalive with players, their links, listing and the TURN credential the host holds, answered with its renewal; the listing flip; the leave |
| `/v1/lobbies`, `/v1/join` | the client | the list (its own rate class, 120 a minute per address), each row with the host's `identity` (its key) and `proved` (whether the host signed for it), one word for how its players reach the host (relay, direct, lan, or none before anyone has joined) and the counts behind it, and `build_sha`, `build_key` and `build_sig`: the host's own claim of its build, recorded as sent: a field of the wrong type reads as none (no hash, key 0, an empty signature), and a claim whose hash, key and signature do not fit together is dropped with one log line (the master verifies nothing about the build claim); the dialing information for a lobby |
| `/v1/join` by `code`, `/v1/code/renew` | the client; the host | every create is answered with a join `code` and its `codeTag` (a tag the master signs with `COOP_CODE_SECRET`, which the host sends back after a restart so its code survives); the code is in no list, detail or find. `/v1/join {"code"}` answers as a join by id and also for a hidden row; it has its own limits (10 a minute per address, and `COOP_JOIN_CODE_MISS_PER_MIN` codes that match nothing for the whole master), and the master logs no character of a code. `/v1/code/renew` draws the host a new code and ends the old one. [?] |
| `/v1/latest`, `/healthz` | the client; an operator | the newest release per game version (`games`, from `COOP_LATEST_GAMES`), with the 0.9.0n entry as the `proto`/`mod` older clients read; liveness |
| `/v1/thanks` | the client, on opening the browser | the thanks list's text |
| the signaling lines | both peers | the greeting, the challenge and its proof, the forwarded candidates |

### What a hosted game tells the server list

What a game sends while it is hosted, whether it is shown in the browser (listed) or not (hidden). The create is sent once when hosting
starts, and again if the server list forgot the game; the beat is sent every 30 seconds. The server list also sees the address the
request came from. Showing or hiding the game, asking for a new join code and ending the game each send one short request with the game's
own id and token, and nothing about the game or its players. A hidden game is still registered: that is how its join code works. [?]

| What | Fields | Sent with | Hidden | Listed |
|---|---|---|---|---|
| The game's name | `name` | create | yes | yes |
| The game and the Multivoid build it runs | `game`, `game_build`, `proto` | create | yes | yes |
| The build's signature, when this install has one | `build_sha`, `build_key`, `build_sig` | create | yes | yes |
| Whether it asks for a password (never the password), which the host may change while the game runs | `locked` | both | yes | yes |
| How friends connect, for a port forwarding game | `conn`, `direct_port` | create | yes | yes |
| The host's key: this install's public key, the same for every game this install hosts | `identity` | create | yes | yes |
| Proof that the host holds that key | `nonce`, `proof` | create | yes | yes |
| The join code and its tag, once the game holds them, so the code survives a restart of the server list (never sent over plain http to another machine) | `code`, `codeTag` | create | yes | yes |
| How many players it seats | `players_max` | both | yes | yes |
| How many are in now | `players_cur` | beat | yes | yes |
| Whether it is shown | `listed` | both | yes (false) | yes (true) |
| Whether the game has started | `started` | both | yes | yes |
| The game's id and token from the server list, and the name of its relay credential when it holds one | `sessionId`, `token`, `turn_user` | beat | yes | yes |
| The name of the world | `world` | create | no | yes |
| The day and the mode, once they are known | `day`, `mode` | both | no | yes |
| The round trip from the host to each of the server list's TURN relays, when it lists two or more, and the relay the host's setting names | `relay_ms`, `relay_wish` | create | yes | yes |
| Whether it runs custom content | `custom` | both | no | yes |
| Whether cheats are on | `cheats` | both | no | yes |
| Who is playing, with how long each has played | `players` | both | no | when the host shows names |
| Whether names are shown | `names` | both | yes (false) | yes |
| The description (left out when the request has no room for it) | `desc` | both | sent empty | yes |
| How the players reach the host (counts of relayed, direct and LAN) | `links` | beat | no | yes |

Hiding a game later sends the same hidden beat, which empties the names and the description the server list held. A change of the
description is taken by the server list once a minute, so a game hidden and shown again within that minute may show no description for up
to a minute. [?]

## Late join

Not applicable: the servers act before a session exists. A lobby whose host died lingers at
most until its heartbeats lapse.

## Known limits

| Limit | Evidence |
|---|---|
| The signaling leg is plaintext, so an on-path attacker can relay the registration challenge and hold a victim's name; encrypting it is the next transport item | `[V]` `coop/net/signaling_client.h` |
| The masters do not share lobbies: a game is found only on the master it was announced to, and a player sees one master's list at a time | `[V]` `coop/net/master_slots.h`, `coop/net/lobby_client.h` (`RefreshAsync`) |
| The official master's address is compiled into each build; the Custom slot is the player's own `net.master_custom` | `[V]` `coop/net/protocol.h` (`kOfficialMaster`), `coop/net/master_slots.h` |
| The `http://` downgrade grammar still ships and is queued for removal | `[V]` `coop/net/http_client` |

## Code map

| Concept | Files |
|---|---|
| the services | `server/src/bin/master.rs`, `server/src/bin/signaling.rs`, `server/src/lobby.rs`, `server/src/lobby/host.rs`, `server/src/lobby_proof.rs`, `server/src/ice.rs`, `server/src/version_gate.rs`, `server/src/tls.rs`, `server/src/common.rs`, `server/README.md` |
| the mod's master client | `coop/net/master_slots`, `coop/net/lobby_client`, `coop/net/lobby_announcer`, `coop/net/http_client`, `coop/session/session_manager` |
| the rendezvous | `coop/net/signaling_client.h`, `coop/net/ice_config.h`, `coop/net/ice_policy.h`, `coop/session/host_start` |
