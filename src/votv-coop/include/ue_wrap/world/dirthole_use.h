// ue_wrap/world/dirthole_use.h -- standalone engine access for the two events of a hole (Adirthole_C and its rake subclass) a player's use
// of it and a ball's overlap run: dirthole_C::playerUsedOn, which fills the hole with a dirtball and buries any other held item in it, and
// the bound event of its box component's begin overlap, which ends a dirtball (or a chipType 9 clump) and the hole. Principle-7
// engine-wrapper layer: reflected calls of the game's own bodies by name; no network logic and no coop state (coop::bury_use_* own them).

#pragma once

#include <cstdint>

namespace ue_wrap::dirthole_use {

// Whether `actor` is a prop_dirtball_C (or of a class below it): the one actor the hole's own verb fills it with when the player holds it
// (dirthole.cpp:696 casts the held actor to that class). A garbageClump of chipType 9, which a dirt pile's grab yields, is not one: it
// fills a hole through the box overlap alone. False for null. Game thread.
bool IsDirtball(void* actor);

// Whether `actor` is what a hole's box overlap ends the hole on (the overlap branch of dirthole.cpp's ubergraph): a prop_dirtball_C, or a garbage clump of chipType
// 9. False for null, and for an actor of any other class. Game thread.
bool FillsHole(void* actor);

// `hole`'s playerUsedOn with `player` (a mainPlayer_C, the puppet of a client for the host's run) and `holdObject` (its holding actor, which
// may be null: the body reads the player's own), the hit and the look-at component empty and the hold name none: the game's own call from
// mainPlayer_C::useSelectedAction minus the trace. True when the call was made (the body's own refusal, the filterItems hint, is not an
// error); false for a hole, a player or a class that does not resolve. Game thread.
bool PlayerUsedOn(void* hole, void* player, void* holdObject);

// Whether `actor` stands at `hole`'s box (its component `Box`, a UBoxComponent: dirthole.cpp:9): the actor's location, taken into the
// box's own axes by its world rotation (K2_GetComponentRotation) about its world centre, within the box's scaled half-extent
// (GetScaledBoxExtent) plus `toleranceUU` on each axis. A tilted hole's box is tested as it stands. Unknown when the box, its extent, its
// rotation or either location does not read. Game thread.
enum class AtBox : uint8_t { Unknown, Outside, Inside };
AtBox ActorAtBox(void* hole, void* actor, float toleranceUU);

// `hole`'s box begin-overlap event with `otherActor` as the overlapping actor (the other component, the sweep and the body index empty).
// True when the call was made. Game thread.
bool BoxOverlap(void* hole, void* otherActor);

}  // namespace ue_wrap::dirthole_use
