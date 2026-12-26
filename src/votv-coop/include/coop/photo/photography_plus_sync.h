// coop/photo/photography_plus_sync.h -- the progress of the Photography Plus mod, one for the whole base: its photo tasks,
// the photographs they count, the bestiary, its shop, its credits and its story. A lane that sleeps when the mod is absent.
//
// THE HOST'S MOD IS THE ONE THAT RUNS THE STORY. Left alone, every peer's copy rolls its own daily task, pays its own
// rewards and mails its own letters. On a client the functions that do so are refused, the letters come over the e-mail lane
// and the money over the balance lane. What a client's player does -- a photograph recorded, a page bought, a bestiary
// picture deleted -- the client's own copy notes as it always did; the lane sees the change and asks the host for the same
// one, and the host's answer is the value everybody holds. A client's change the host does not let through is put back.
//
// The mod names a photograph by its number in the laptop's album, so this lane needs the shared album (coop/photo/album_sync).
// Which value is whose is photo_progress_wire's table. Game thread throughout.

#pragma once

#include "coop/net/protocol.h"

#include <string>

namespace coop::net { class Session; }

namespace coop::photography_plus_sync {

// Store the session and register the watches. Idempotent.
void Install(coop::net::Session* session);

// Each game tick: the values the mod wrote since the last one, and a joiner still owed the whole set.
void Tick();

// HOST: every shared value to a joiner at its world-ready.
void QueueConnectBroadcastForSlot(int slot);

// Wire handlers: the host's values to a client, and a client's changes to the host.
void OnState(const coop::net::BlobChunkPayload& p, int senderSlot);
void OnAsk(const coop::net::BlobChunkPayload& p, int senderSlot);

void OnDisconnectSlot(int slot);
void OnDisconnect();

// What the lane did this session, for a drill.
struct Counts {
    unsigned statesSent = 0, valuesTaken = 0, asksSent = 0, changesRun = 0, refused = 0, held = 0;
    bool     whole = false;  // a client: the host's whole set has come
};
Counts Read();

// A value was written from here as this player's own mod would (coop/photo/photo_trip, a drill): the call is ours, which the
// watch passes over.
void NoteOwnWrite();

// CLIENT: asks the host to run a step of the mod's (coop/photo/photo_story names them) about the prop of key `key`, if any.
void AskStep(const std::wstring& id, const std::wstring& key);

}  // namespace coop::photography_plus_sync
