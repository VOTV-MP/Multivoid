// coop/creatures/roach_consume.h -- a client's stomped or eaten roach is asked of the host as it goes.
//
// The game's stomp, eat and fall paths remove a roach through cockroachMaster_C::deleteRoach, so a client watches that
// body: at its entry the array still holds the roach, and RoachConsumed carries where the host's last snapshot has it,
// which is what the host matches against. Until the host has handled the ask its snapshots still list the roach, so the
// client leaves that entry out of what it applies (coop/creatures/roach_sync). Game thread throughout.
//
// A crush leaves a husk, prop_deadRoach_C, a prop for 300 s: the game bears it (dedt, tryCrush) just before it deletes the
// roach. The husk is the host's: a client's birth of it is refused and the ask that follows says so, and the host makes the
// husk where its own roach lies, a keyed prop every peer gets as any host birth. An eaten roach leaves none.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::roach_consume {

// A client's roach and the host entry it mirrors.
struct Mirrored {
    void* comp;        // the roach's static mesh component
    ue_wrap::reflection::SlotId idx;       // its slot and serial, the liveness check
    int ordinal;       // the entry's place in the host's snapshot
    float x, y, z;     // where that snapshot has it
};

// Cache the session; watch deleteRoach the first time.
void Install(coop::net::Session* session);

// CLIENT, after a snapshot is applied: the roaches `master` holds now, the array at `roachesOffset`, and the host's count.
void Track(void* master, int32_t roachesOffset, std::vector<Mirrored>&& roaches, int hostTotal);

// CLIENT, before a snapshot of `hostTotal` roaches is compared: each roach the count fell by answers
// the oldest entry kept; an entry kept through eight snapshots (the host refused the ask) is dropped.
void NoteSnapshot(int hostTotal);

// Is the host's entry at `ordinal` a roach already consumed here, to be left out of the snapshot?
bool LeftOut(int ordinal);

// CLIENT, every frame: an ask whose send was refused goes again.
void Retry();

// CLIENT, inside BeginDeferredActorSpawnFromClass (coop/world/shared_births): is this birth of `cls` by `source` the husk of a
// roach the host's snapshots drive? True has the caller refuse it, and the next deleteRoach's ask carries it.
bool TakesHusk(void* cls, void* source);

// HOST: the husk of the roach `comp`, as the game bears it: at the roach's place, turn and size, for 300 s. Called before the
// roach is deleted. False when it was not made.
bool MakeHusk(void* comp);

// Our own deleteRoach calls run inside one of these, so the watch asks nothing for them.
class OwnDelete {
public:
    OwnDelete();
    ~OwnDelete();
    OwnDelete(const OwnDelete&) = delete;
    OwnDelete& operator=(const OwnDelete&) = delete;
};

// Session teardown: the tracked roaches, the asks and the left-out entries go; the watch stays.
void Reset();

// [dev] the roach drill's stomp arm. The asks sent in this process.
uint32_t DevAsksSent();
// [dev], CLIENT: `player` steps on the first tracked roach, by the call the game's footstep makes (the master's
// steppedOn with a hit on the roach). False when there is no roach to step on or the call could not be made.
bool DevStomp(void* player);

}  // namespace coop::roach_consume
