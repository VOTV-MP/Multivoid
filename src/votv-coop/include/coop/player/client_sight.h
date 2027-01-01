// coop/player/client_sight.h -- HOST: whether a client is looking at a place.
//
// 0.9.0n changes some things only while nobody looks: it asks WasRecentlyRendered, which knows this machine's own camera. The
// host's roll for such a thing asks here for the others, by each puppet's place and the aim its pose stream carries. No trace is
// made: a thing behind a wall counts as seen, which only puts a roll off. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::client_sight {

// A client's body within `cm` of `at`, its look within the half angle of a wide screen's corner of it.
bool AnyLooksAt(const ue_wrap::FVector& at, float cm);

}  // namespace coop::client_sight
