// coop/creatures/npc_sync_internal.h -- IMPLEMENTATION-PRIVATE shared seam between
// npc_sync.cpp and npc_sync_install.cpp ONLY.
//
// NOT a public header (lives under src/, not include/): it declares the destroy callback that
// npc_sync.cpp defines and npc_sync_install.cpp registers, which is not part of the public
// npc_sync.h surface. npc_mirror / npc_pose_host / npc_world_enum stay accessor-only consumers of
// the public header -- do NOT include this.
//
// Same family pattern as coop/props/remote_prop_internal.h.

#pragma once

namespace coop::npc_sync {

// The K2_DestroyActor PRE observer (defined in npc_sync.cpp; registered by Install).
void NpcDestroy_PRE(void* self, void* function, void* params);

}  // namespace coop::npc_sync
