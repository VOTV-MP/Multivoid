// coop/voice/jam.h -- the radios' jam: while the host's game runs an event, the host drops the radio frames it is sent and sends none
// of its own (coop/net/radio_relay), and nobody hears a radio; with the reach rule off no frame is on the radio. The truth is the game's own count, mainGamemode_C::activeEvents (what
// refuses sleep and blocks a save), which lib_C::setEvent changes and the SAT console's `scrape` zeroes without calling it, so the count
// is read on the game thread at each edge where it can have moved, and stored in the session's atomic, the net thread's one read:
//   - lib_C::setEvent's post (coop/world/event_active_sync), which sees the game's own clamp;
//   - the SAT console's body post (coop/interactables/sat_console_sync), where `scrape` ends;
//   - a world change (a new gamemode starts at 0, or at an event its own save runs);
//   - the start of hosting (an event that ran before the lobby opened has no edge a session sees).
// Each READS the game's value; none stores a constant. A client never jams: the host drops, and a relayed radio frame is its own to play.
// Game thread throughout, but for the session's atomics, which the net thread reads.

#pragma once

namespace coop::net { class Session; }

namespace coop::voice::jam {

// Every pump tick, from voice_chat::Install: caches the session, registers the world-change listener once, and on a host's first tick of
// a session reads the count (the start of hosting).
void Install(coop::net::Session* session);

// The count may have changed: HOST, read the game's activeEvents and store it in the session. Logs the jam's start and, at its end, how
// many radio frames the host dropped in it. A client: nothing.
void OnCountEdge();

// The SAT console's body post: OnCountEdge, but for the developer red voice_jam_edge_off, which leaves the console's edge unregistered.
void OnConsoleEdge();

// A session ended: the next one reads its count again.
void OnDisconnect();

}  // namespace coop::voice::jam
