// coop/creatures/npc_mirror_murderfur.h -- what a client's copy of the murder kerfur is set up with, for its family row
// (npc_mirror_families). Src-local. Game thread.

#pragma once

namespace coop::npc_mirror_murderfur {

// Set the copy up; `adopted` is a twin the client's own save loaded. False when a part of it did not take.
bool SetUp(void* actor, bool adopted);

}  // namespace coop::npc_mirror_murderfur
