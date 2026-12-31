#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RpgRocketPose;
}
namespace ue_wrap { struct FVector; }

namespace coop::shots::rpg {

// The lane is driven beside the shots, never from inside them: it judges and shows through them.
void Install();
// After coop::shots::Tick, so a rocket's report is judged before its first pose.
void Tick(net::Session& session);
// A hand mirror was made for `slot` (hand_item): its aim rebinds at the next write, and a launcher is readied.
void PrepareHandMirror(uint8_t slot, void* launcher);
// Before coop::shots::OnDisconnect when disconnecting: it ends its copies while their counts stand.
void OnWorldChange(bool disconnecting);

// [dev] The hardening drill's seams into the real paths: a slot's occupant replaced, a mirror's aim write, a rocket's
// sampled pose.
void OnSlotReplacedForDrill(int slot);
bool WriteAimForDrill(void* launcher, bool show, const ue_wrap::FVector* point);
void ResetAimForDrill();
bool PackRocketPoseForDrill(void* actor, uint16_t seq, net::RpgRocketPose& out);

}  // namespace coop::shots::rpg
