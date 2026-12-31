// coop/dev/skin_rig_drill.h -- [dev] a kerfur skin goes on whole once its class is loaded (coop/player/skin_effects),
// and its effect rig reads no transform off a construction-script template that is no scene component
// (ue_wrap/engine/scs_rig). skin_rig_drill=1 on every peer, with a player wearing a kerfur skin on the host and on
// client 1. The first six asks whether a class is still loading are answered yes. The host says
// `rig: VERDICT skin-rig`: PASS once, after those six waits, a rig is built here with such a template skipped and this
// player's own body wears its skin; FAIL when that body does not. Any peer says FAIL when such a template was read or a
// class still loading was walked. Reds: scs_rig_scene_check_off (the template's transform is read, as before) and
// skin_wait_off (nothing waits for a loading class).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_rig_drill {

// Forces the waits, once a process: before the first skin is put on. A latched read when the drill is off.
void TickLoad();

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::skin_rig_drill
