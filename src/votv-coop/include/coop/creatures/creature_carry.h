// coop/creatures/creature_carry.h -- what a creature of the host's has in its hand moves on the guests.
//
// A lane that sees its creature take a prop names the pair here, with its own test of whether the creature still has
// it. The prop is claimed for the driven-prop channel (coop/props/prop_drive_host) once it has an element id, and
// again after a player who took it has let it go. The record goes, the stream coasting to where the prop rests, when
// the creature has it no longer, when either of the two is gone, or when the creature ends. One record a creature.
//
// Coop layer; game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::creature_carry {

// What the taker's test answers: the creature has the prop, it has it no longer, or that could not be read.
enum class Has : uint8_t { Yes, No, Unread };

// Tick asks with live pointers. Recheck asks with the prop as it was recorded, which may be destroyed by then: the
// test a caller of Recheck gives compares it and reads nothing from it.
using StillHas = Has (*)(void* creature, void* prop);

// The subscription to the creatures' ends, once per process; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// `creature`, a host's own that the guests see, has `prop` in its hand now. An earlier record of the same creature
// ends first. Game thread.
void Took(void* creature, void* prop, StillHas stillHas);

// The creature's graph has run: its record goes if its test says No, and stays on Yes or Unread. Game thread.
void Recheck(void* creature);

// Host: the recorded props claimed, and a record dropped unless its test says Yes. Costs one size check when nothing
// is carried. Game thread.
void Tick();

// At the session's end the records go; a host whose last guest left keeps them, and its creature its prop.
// Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::creature_carry
