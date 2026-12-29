// coop/props/hung_props.h -- a prop that hangs: a player fixed it in the air or against a wall, or a pin or nail holds it.
//
// The game's lockObject (the middle mouse button) drops the held prop and puts its body to sleep where it stands; it hangs
// there until something touches it. A release says so by its flags (prop_wire_parity::HangsAtEdge) and every copy sleeps at
// the same pose. A nail between two props holds nothing on a client (coop/building/building_nail breaks the copy's
// constraint), so the prop it holds hangs there only while its body sleeps too.
// HOST: this module gives a hanging prop a coasting row (prop_drive_host), whose End puts every copy to sleep at the host's
// pose: when a nail is driven, and for all of them when a joiner's world is up, since a body loaded or born there is awake
// and falls while the host's never moves. Rows are opened only within the births' share of the coast cap; the rest wait.
// [dev] hung_off: no copy sleeps at a release and no row opens. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::hung_props {

// False under [dev] hung_off.
bool Enabled();

// HOST: `actor` was let go asleep, by this player or by a client.
void NoteFixed(void* actor);

// HOST: `nail`'s own nailNail ran: the props at its ends are followed to their rest.
void OnNailed(void* nail);

// HOST: a joiner's world is up: every prop that still hangs is followed again.
void OnPeerWorldReady();

// HOST, per tick, ahead of the drive's publish: opens the rows owed.
void Tick();

// CLIENT: the host's End put `actor` to sleep at this pose. While this client's own load settles, its churn still wakes bodies,
// and a prop that hangs falls: one that sinks straight down from the pose with no stream and no hand on it is put back.
void NoteEnd(void* actor, uint8_t physFlags, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

// CLIENT, per tick.
void TickClient();

// The session ended: the owed rows go. What hangs is kept, since it hangs for the next session's guests too.
void OnDisconnect();

}  // namespace coop::hung_props
