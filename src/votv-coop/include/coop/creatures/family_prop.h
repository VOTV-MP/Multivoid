// coop/creatures/family_prop.h -- a creature family whose actor is a prop (the murder kerfur). The prop lanes bring it to
// the guests and end it, and it keeps its Prop element; here its copy gets the brain-off of its family's row and the
// creature lanes hear of it. The show lanes register their halves here at boot, so this file needs none of them.
// Coop layer; game thread.

#pragma once

#include "coop/element/element.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::family_prop {

// Take the session. Safe every tick.
void Install(coop::net::Session* session);

// Session end: the copies are forgotten.
void OnDisconnect();

// CLIENT: a host prop's mirror is about to have its BeginPlay run; one of a parked family is marked, so the graph
// watches refuse it. A no-op on the host and for every other class.
void BeforeFinish(void* actor);

// CLIENT: a mirror prop was bound to `eid`, on whichever route. For a parked family's, once per body: the mark (when
// BeforeFinish did not make it, the client's own save loaded the twin), its event count, its presentation, its park and
// its looks. A no-op on the host and for every other class.
void Bound(coop::element::ElementId eid, void* actor);

// The copy that stands here for the host's creature `eid`: an Npc's mirror, else a marked prop mirror. Null for none.
void* CopyOf(coop::element::ElementId eid);

// HOST: the element id of `actor` when it is a parked family's own prop, else kInvalidId; and the live actor of such an
// id, else null.
coop::element::ElementId HostEidOf(void* actor);
void* HostActorOf(coop::element::ElementId eid);

// HOST: a parked family prop's PropSpawn was sent (`slot` -1, to every ready guest) or its joiner's prop snapshot
// finished (`slot`): its event count and its looks follow. A no-op for every other class.
void Announced(coop::element::ElementId eid, void* actor, bool sent, int slot);

// HOST: the prop snapshot of the guest in `slot` finished: every standing family prop is announced to it.
void AnnounceToSlot(int slot);

// The show copy's two halves: a copy was bound, a copy ended.
using CopyListener = void (*)(coop::element::ElementId eid);
void SetCopyListeners(CopyListener bound, CopyListener ended);

// The show host's half of a spawn that reached the guests, in npc_sync's shape for a creature's.
using SpawnSentFn = void (*)(uint32_t eid, void* actor, const char* className, size_t classLen, bool sent, int slot);
void SetSpawnSentListener(SpawnSentFn fn);

}  // namespace coop::family_prop
