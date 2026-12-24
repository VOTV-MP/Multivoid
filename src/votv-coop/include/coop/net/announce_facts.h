// coop/net/announce_facts.h -- what this host tells the master beyond the session: the save's day, the game mode, the
// server's description, whether the host's one offer list holds custom content (content_policy/host_offer), whether
// cheats are on (net.cheats), and who is playing (nick, time in the game, which is the host), kept as one snapshot for the announcer's thread, which may not
// read the game.
//
// The writers are the game thread's: the roster ledger's transitions (a seat taken, left, named, or kept out of the
// list by its player's own switch), the rows net.list_names, net.description, net.show_my_name and net.cheats, and one
// read per beat of the day the save keeps. They act only while this peer hosts: the snapshot is cleared when a hosting begins and
// when it ends, so a stale player or day never reaches a lobby it was not made for.

// No function writes the day: the cycle's tick increments it inline in its Blueprint, which no hook of ours sees, so
// it is READ on the game thread once per beat and the beat sends the last answer. The time sync's read is not reused:
// it returns before reading while no guest is connected, and a lobby with no guest must still show its day.
//
// MTA's game server answers a query with its players inline, cut to fit its packet (ASE.cpp:491-509), and its master
// list carries none; here the host's beat carries them, cut to the announcer's byte budget (announce_body.h).

#pragma once

#include "coop/net/lobby_facts.h"

namespace coop::net::announce_facts {

// Boot, game thread, once, before any session: subscribes the roster ledger and the rows, and reads the rows.
void Install();

// A hosting begins / ends: the snapshot's players, day and mode are cleared, and the writers wake / sleep. Any thread (the
// session start and the lobby's end run on the timeline thread).
void BeginHosting();
void EndHosting();

// The host's session has started and listens (`Session::Start` returned ok): the beat that follows tells the master, which
// checks the row only from then on. Cleared with the snapshot at each hosting's start and end. Any thread; a no-op while
// no hosting is on.
void SetLobbyStarted(bool started);

// The announcer's reads, any thread: a copy of the snapshot; and the request for the game-thread reads (the day, and the
// mode while it is unread), which the next beat sends. One read is in flight at most.
lobby::LobbyFacts Copy();
void RequestRead();

// The lobby-facts drill's red arm, read at Install: the host ignores the join's hide-my-name bit. False in every other run.
bool SelfHideRed();

// Who asks the announcer for a beat at once: a change of the list-names switch (of this host's own name switch, or of the
// cheats switch) must reach the master without waiting for the next 30 s mark. Set once, at boot.
void SetBeatRequester(void (*fn)());

}  // namespace coop::net::announce_facts
