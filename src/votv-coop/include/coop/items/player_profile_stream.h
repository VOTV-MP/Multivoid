// coop/items/player_profile_stream.h -- the player profile as a bulk type (coop/net/bulk): the sink that receives one in
// either direction, and, per direction and per guest on the host, the newest stream and what it is owed.
// coop/items/player_inventory_sync.cpp drives it. Game thread.
//
// A hand-over is a change the host makes to a guest's stored profile. The host mints a serial for it (per slot, from 1;
// 0 is none) and sends the change to the guest as news: a profile in bytes 1-4 of whose stream meta stands the serial.
// Every profile the guest sends carries the newest serial it has filed in the same bytes, and the host does not store one
// that is older than the slot's newest hand-over. MTA removes a pickup and then gives, host authored
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPickup.cpp).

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

// What a guest does with news of a hand-over; true says it holds it, and the host then sends it no more. A serial the
// guest already holds or has filed is answered true without asking. Registered once, before the first news.
using NewsFn = bool (*)(uint32_t serial, Arrived& arrived);
void SetNewsHandler(NewsFn fn);

// What is added to the items of a profile about to be sent; false holds the send. Registered once.
using OutgoingFn = bool (*)(ue_wrap::inventory::PlayerInventory& items);
void SetOutgoingFn(OutgoingFn fn);
bool CompleteOutgoing(ue_wrap::inventory::PlayerInventory& items);

// ---- client: this player's profile, to the host ----

// Whether a profile of identity `hash` is due: a new one at once; the one on its way not again; an applied one again
// after `cadence`; a failed one after a wait that doubles from 1 s to 30 s.
bool Due(uint64_t hash, std::chrono::steady_clock::duration cadence);

// Send it; a newer one replaces one that has not started. False when no stream could be queued, and `ended` is then
// dropped. Else `ended`, when given, runs once, when the newest stream ends, told whether the host applied it.
bool SendToHost(std::vector<uint8_t> blob, uint64_t hash, std::function<void(bool)> ended);

// [dev] pack_hold_profile: the last profile SendToHost queued goes once more, byte for byte, under the serial it carried.
// False when none was kept or no stream took it. `ended` is told whether the host applied it, and that serial.
bool ResendLast(std::function<void(bool done, uint32_t serial)> ended);

// Whether the newest stream carried `hash` and the host applied it.
bool Applied(uint64_t hash);

// The newest hand-over this player's profile holds: every profile sent from now on carries it. An older one is ignored.
void Cover(uint32_t serial);

// ---- host: a guest's profile, to that guest ----

// Whether the slot is owed its push: none on its way, none applied, and past the wait after one that failed.
bool PushOwed(int slot);

// `emptied` rides meta byte 0. `applied`, when given, runs if the guest applies it. False when no stream could be queued.
// A push ends the slot's hand-overs: its serial starts again.
bool PushToSlot(int slot, std::vector<uint8_t> blob, uint8_t emptied, std::function<void()> applied);

// ---- host: news of a hand-over, to that guest ----

// Owe the slot `blob` as news under its next serial and send it; returns the serial, 0 for no such slot. It goes again
// after a stream of it ends without the guest taking it, after a wait that doubles from 1 s to 30 s, until one does or
// the slot departs.
// `eid` names the prop in the log.
uint32_t SendNews(int slot, uint32_t eid, std::vector<uint8_t> blob);

// Whether the slot's newest hand-over has no profile that covers it yet.
bool Uncovered(int slot);

// Whether another seat holds the slot's identity by a later join, so the slot's profiles are refused.
bool GuidHeldByNewerJoin(int slot);

// Sends again the news that is due.
void Tick();

// The slot's connection is gone: its push is owed to whoever takes the slot next.
void OnDisconnectForSlot(int slot);

// The session is over, or the last client left: nothing is on its way.
void OnDisconnect();

// The latch's and the serials' rows, on latches of their own. Any thread.
bool RunSelftest();

}  // namespace coop::player_profile_stream
