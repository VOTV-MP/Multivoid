#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RpgRocketPose;
}
namespace ue_wrap { struct FVector; }

namespace coop::shots::rpg {

void Install();
void Tick(net::Session& session);
void OnPeerWorldReady(int slot);
uint32_t ViewerWorld(int slot);
// A hand mirror was made for `slot` (hand_item): its aim rebinds at the next write, and a launcher is readied.
void PrepareHandMirror(uint8_t slot, void* launcher);
void OnWorldChange(bool disconnecting);

// [dev] The hardening drill's seams into the real paths: a slot's occupant replaced, a mirror's aim write, a rocket's
// sampled pose.
void OnSlotReplacedForDrill(int slot);
bool WriteAimForDrill(void* launcher, bool show, const ue_wrap::FVector* point);
void ResetAimForDrill();
bool PackRocketPoseForDrill(void* actor, uint16_t seq, net::RpgRocketPose& out);

}  // namespace coop::shots::rpg
