// coop/building/building_nail.h -- a nail the host builds, as every peer holds it.
//
// HOST: a nail's birth and every state carry its suffix, read at the send (SuffixOf): the element ids of its two ends and
// of the actor it is attached to, and its transform relative to that actor.
// Game thread.

#pragma once

#include "coop/building/building_state.h"

namespace coop::building_nail {

// HOST: `nail`'s suffix as it stands now. An end or an attachment that is no element (a None key, level geometry, the
// Landscape, a tree) reads as 0. False when the nail's ends, attachment or root cannot be read.
bool SuffixOf(void* nail, coop::building_state::NailSuffix& out);

}  // namespace coop::building_nail
