// coop/props/hung_props.h -- a prop that hangs: a player fixed it in the air or against a wall, or a pin or nail holds it.
//
// The game's lockObject (the middle mouse button) drops the held prop and puts its body to sleep where it stands; it hangs
// there until something touches it. A release says so by its flags (prop_wire_parity::HangsAtEdge) and every copy sleeps at
// the same pose. A nail between two props holds nothing on a client (coop/building/building_nail breaks the copy's
// constraint), so the prop it holds hangs there only while its body sleeps too.
// HOST: this module gives a hanging prop a coasting row (prop_drive_host), whose End puts every copy to sleep at the host's
// pose: when a nail is driven, and for all of them when a joiner's world is up, since a body loaded or born there is awake
// and falls while the host's never moves; and when one wakes by
// itself (its nail is pulled, a thing hits it). Rows are opened only within the births' share of the coast cap; the rest wait.
// [dev] hung_off: no copy sleeps at a release and no row opens; hung_wake_off: no wake is read. Game thread.

#pragma once

namespace coop::hung_props {

// HOST: `nail`'s own nailNail ran: the props at its ends are followed to their rest.
void OnNailed(void* nail);

// HOST: a joiner's world is up: every prop that still hangs is followed again.
void OnPeerWorldReady();

// HOST, per tick, ahead of the drive's publish: opens the rows owed, and while a guest is connected reads at 4 Hz whether a prop
// that hangs woke. A read, because nothing announces it: the game's bodies are born with the wake notice off.
void Tick(bool connected);

// The session ended: the owed rows go. What hangs is kept, since it hangs for the next session's guests too.
void OnDisconnect();

}  // namespace coop::hung_props
