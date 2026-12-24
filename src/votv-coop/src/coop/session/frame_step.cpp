// coop/session/frame_step.cpp -- see coop/session/frame_step.h.

#include "coop/session/frame_step.h"

#include "coop/creatures/npc_mirror.h"
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/remote_prop.h"
#include "coop/props/trash_clump_pose_stream.h"
#include "coop/world/world_actor_sync.h"
#include "ue_wrap/engine/world_identity.h"

namespace coop::frame_step {
namespace {

bool g_open = false;  // game thread

void OnWorldChange() noexcept { g_open = false; }

}  // namespace

void NoteTick(bool mayStep) {
    static const bool sListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)sListening;
    g_open = mayStep;
}

void Run(coop::net::Session& session) {
    if (!g_open || !session.running()) return;
    // Each step keeps its own role gate.
    coop::prop_drive_stream::StepDrives();
    coop::npc_mirror::StepMirrors();
    coop::world_actor_sync::StepMirrors();
    coop::trash_clump_pose_stream::StepDrives();
    coop::puppet_drive::StepBodies();
    coop::remote_prop::StepDrives();   // after the bodies, as the tick has it
}

}  // namespace coop::frame_step
