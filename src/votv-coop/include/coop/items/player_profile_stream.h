// coop/items/player_profile_stream.h -- the player profile as a bulk type (coop/net/bulk): the sink that receives one in
// either direction, and, per direction and per guest on the host, the newest stream and what it is owed.
// coop/items/player_inventory_sync.cpp drives it. Game thread.

#pragma once

#include "coop/items/player_profile.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>

namespace coop::net { class Session; }

namespace coop::player_profile_stream {

// A profile that arrived: its bytes and what the bulk worker parsed of them.
struct Arrived {
    std::vector<uint8_t> bytes;
    coop::player_profile::Profile profile;
};

// What the lane does with one. False refuses the stream.
struct Handlers {
    bool (*fromGuest)(uint8_t slot, Arrived& arrived) = nullptr;             // host: a guest's profile
    bool (*fromHost)(Arrived& arrived, uint8_t emptied) = nullptr;           // client: the host's apply blob
};

// Register the bulk type; the registry keeps the first. Any time before the first profile.
void Install(coop::net::Session* session, const Handlers& handlers);

// ---- client: this player's profile, to the host ----

// Whether a profile of identity `hash` is due: a new one at once; the one on its way not again; an applied one again
// after `cadence`; a failed one after a wait that doubles from 1 s to 30 s.
bool Due(uint64_t hash, std::chrono::steady_clock::duration cadence);

// Send it; a newer one replaces one that has not started. False when no stream could be queued, and `ended` is then
// dropped. Else `ended`, when given, runs once, when the newest stream ends, told whether the host applied it.
bool SendToHost(std::vector<uint8_t> blob, uint64_t hash, std::function<void(bool)> ended);

// Whether the newest stream carried `hash` and the host applied it.
bool Applied(uint64_t hash);

// ---- host: a guest's profile, to that guest ----

// Whether the slot is owed its push: none on its way, none applied, and past the wait after one that failed.
bool PushOwed(int slot);

// `emptied` rides meta byte 0. `applied`, when given, runs if the guest applies it. False when no stream could be queued.
bool PushToSlot(int slot, std::vector<uint8_t> blob, uint8_t emptied, std::function<void()> applied);

// The slot's connection is gone: its push is owed to whoever takes the slot next.
void OnDisconnectForSlot(int slot);

// The session is over, or the last client left: nothing is on its way.
void OnDisconnect();

// The latch's rows, on a latch of their own. Any thread.
bool RunSelftest();

}  // namespace coop::player_profile_stream
