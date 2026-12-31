// coop/props/velocity_stick.h -- a thrown blade's stick (velocityStuck_C), the host's on every copy.
//
// The velocityStuck component (the knife, the screwdriver, the dart, the crowbar and the other props that carry it) sticks
// its prop into what a hard hit struck: frozen, pushed 10 cm in, attached, stick_cue played; `dd` and awakeUnfreeze undo
// it. Each copy ran its own hit, so a blade stuck on one machine flew on or fell on the others. Now a client's Hit runs
// only on a copy it authors (its own throw) and is asked of the host (VelocityStickAsk); the host judges the ask (the
// sender alive and driving the prop, the stick near the host's copy) and sticks its copy. The host's Hit sticks the host's
// copy unless a client's row drives it. A stick or unstick made on the host goes to every client (VelocityStick, with the
// struck prop's key); a receiver freezes, attaches and plays the cue, or unfreezes. A joiner is sent every stuck prop at
// its world-ready, without the cue. A row whose prop, or struck prop, is not here yet waits until both have bound (OnBound);
// the blade element's end, a new world and a disconnect drop it. A prop loaded stuck from the save is no stick made here: only
// a component whose Hit ran on this peer commits one. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct VelocityStickPayload;
}  // namespace coop::net

namespace coop::velocity_stick {

// The watches on velocityStuck_C (Hit, its ubergraph) and prop_C.awakeUnfreeze. Idempotent; caches the session.
void Install(coop::net::Session* session);

// CLIENT: the host's stick or unstick, checked by the dispatch. Game thread.
void OnState(const coop::net::VelocityStickPayload& p);

// CLIENT: a prop element's copy bound here; a row that waited for it, as its prop or as the struck one, is applied once
// both are here. Game thread.
void OnBound(uint32_t eid, void* actor);

// The element ended: a row that waited for its bind goes with it.
void OnElementEnded(uint32_t eid);

// HOST: a client's ask, checked by the dispatch; queued for the judge.
void OnAsk(const coop::net::VelocityStickPayload& p, uint8_t senderSlot);

// HOST: judges the queued asks, one a sender's budget allows. Game thread.
void Tick(coop::net::Session& session);

// HOST: every prop stuck now, to the joiner in `slot` alone (its copy's frozen flag came in its row; the attach and the
// pose come here).
void OnPeerWorldReady(int slot);

// What this peer did, for the drill: the sticks and unsticks it applied from the wire, the asks that reached it and those
// it granted and refused.
struct Counts {
    uint32_t applied = 0, asked = 0, granted = 0, refused = 0, joinSent = 0;
};
Counts GetCounts();

// Session teardown.
void OnDisconnect();

}  // namespace coop::velocity_stick
