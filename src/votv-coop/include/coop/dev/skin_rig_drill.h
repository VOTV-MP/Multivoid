// coop/dev/skin_rig_drill.h -- [dev] a kerfur skin's effect rig (coop/player/skin_effects) is built and reads no
// transform off a construction-script template that is no scene component (ue_wrap/engine/scs_rig). skin_rig_drill=1
// on every peer, with a player wearing a kerfur skin (the rig's client 1 does): once a rig is built here the host says
// the verdict `rig: VERDICT skin-rig`, PASS when the walk skipped a non-scene template and read none; any peer says FAIL
// when one was read. Red: scs_rig_scene_check_off (such a template's transform is read, as before).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_rig_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::skin_rig_drill
