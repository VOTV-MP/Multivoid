// coop/save/save_notice.h -- every player learns that the host saved the world. Overview: docs/join.md.
//
// Persistence is the host's alone (coop/save/save_block): a client's world save is blocked, so the game
// shows its SAVED indicator on the host only and a client never knew a save happened. The host hears its
// own world saves at the engine's write (ue_wrap/engine/save_to_slot_hook) -- the hosted world's save
// object under a slot of the game's own, so a join's scratch capture and the save-slot menu's writes do
// not count -- and puts one line in its chat feed and sends WorldSaved. While the game counts an event as
// running, its save shows an error and returns without a write, so the host also watches mainGamemode.save;
// a save told to bypass the event writes the slot without gathering the world. The watch reports only when the
// tests the game runs before its event test (dreaming, the Custom mode, mid air) pass; else nothing is sent. The line
// says the save did not take, or may not have when the event state could not be read. A client puts the same line in
// its feed, naming the host; it goes out Direct, as the host's word to every player. The game's own SAVED indicator
// stays the host's: mainGamemode.saveAnim on a client's gamemode was measured to show nothing.
//
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WorldSavedPayload;
}  // namespace coop::net

namespace coop::save_notice {

// Cache the session, subscribe to the engine's world-save notice and register the save watch. Idempotent.
// Game thread.
void Install(coop::net::Session* session);

// Per gameplay tick: resolve the save watch's name until it is live, and say if it never is.
void Tick();

// Why the game's own save, called now with bypassEvent off, would end without writing the world, or null when none of
// its readable tests refuses (ue_wrap/world/save_refusal: dreaming, the Custom mode, mid air, the event test, then the
// gamemode's disableSave). A test that cannot be read is named, not passed. The string is a literal. GAME THREAD (it
// reads live objects). For a caller that triggers the game's save and waits for its write.
const char* RefusalNow();

// CLIENT: the host saved its world, or tried to during an event. Validated at the router.
void OnWorldSaved(const coop::net::WorldSavedPayload& p);

// The save attempts this session by outcome: the host's own (each WorldSaved it sends) and a client's heard ones.
struct Counts {
    uint32_t savedOk = 0, savedFailed = 0, heardOk = 0, heardFailed = 0;
    uint32_t savedUnknown = 0, heardUnknown = 0;  // written, but an event could not be ruled out
};
// Read-only, for drills. Game thread.
Counts GetCounts();

// Session end: the save count and the once-said latches. Game thread.
void OnDisconnect();

}  // namespace coop::save_notice
