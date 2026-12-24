// coop/creatures/creature_show_host.h -- the host's half of the creature shows: what a host creature shows from inside
// a run its copy does not play is sent as CreatureShow. An act is sent at its call, an audio component's verbs are
// read at the run's end, and a state (a montage, a looping sound, a look) is read from the creature again for a joiner
// and after a send that did not go. Hooks and marks are on only while a guest's world has been ready and a guest is
// here; nothing on the host is cancelled or changed. Coop layer; game thread.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/types.h"

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::creature_show_host {

// Take the session and subscribe to the creatures' spawn sends, to the brain's marked runs and to world changes. Safe
// every tick.
void Install(coop::net::Session* session);

// A guest's world is ready: the hooks and the marks go on. Before the join's creatures are sent. Idempotent.
void Arm();

// Each tick: the states that did not go are read and sent, the shows of births the drain did not enrol are dropped, and
// unlisted assets are named.
void Tick();

// The guest of `slot` left: what was marked for it alone goes.
void OnPeerLeft(int slot);

// The last guest left, or the session ended: the hooks and the marks go off, and everything kept goes.
void OnDisconnect();

// A guest that struck a creature may have played the blow's own look already (hit_target_creature), so the host's
// copy of it goes to every other guest. Held round the creature's addDamage: a sound or an effect of `creature` placed
// exactly at `struck` passes the guest of `slot` by; everything else of that run goes to all. A slot under 1 holds
// nothing back. The hold-back goes by the place alone, not by what the striker's machine played. Game thread.
class ScopedSwing {
public:
    ScopedSwing(const void* creature, const ue_wrap::FVector& struck, int slot);
    ~ScopedSwing();
    ScopedSwing(const ScopedSwing&) = delete;
    ScopedSwing& operator=(const ScopedSwing&) = delete;

private:
    const void* before_;  // what was held before this one
    ue_wrap::FVector beforeStruck_;
    int beforeSlot_;
};

// [dev] The drill's seam: `observer` is called for each show put on the wire, and under a red arm that keeps one off it
// for the show that would have gone, with the slot it went to, -1 for a fan-out to the ready guests. With `held` it
// tells instead of a show kept from the striker of `slot`, whether or not another guest was there to be sent it. Null
// for none; off, a send costs one pointer test.
using SentObserver = void (*)(const coop::net::CreatureShowPayload& p, int slot, bool held);
void SetSentObserver(SentObserver observer);

// [dev] True while the observer is called for an act a birth kept.
bool SendingKept();

}  // namespace coop::creature_show_host
