// coop/dev/rpg_guidance_drill.h -- [dev] rpg_guidance_drill (flight|red|manual, both peers). The host fires the real launcher
// while its guest's join is held, then moves and drops the laser; the guest compares its copy with each pose. The host says
// the one verdict `rig: VERDICT rpg-flight`: PASS once the guest has said its copy's laser went off after it moved; FAIL or
// INVALID with the reason, the host's own or the guest's; INVALID "step <name> waited past 180 s". red leaves a received pose
// unapplied on the watcher and ends FAIL "rocket transform". manual equips a launcher on each peer and says no verdict. After
// its verdict the drill does not run again in this process.

#pragma once

#include <cstdint>

namespace ue_wrap { struct FVector; struct FRotator; }
namespace coop::net {
class Session;
struct RpgPoseBody;
struct RpgRocketPose;
}

namespace coop::dev::rpg_guidance_drill {
bool Measuring();
bool Red();
void Tick(net::Session& session);
void Reset();
void OwnSample(const net::RpgPoseBody& pose);
void ObserveRocket(void* actor, uint16_t seq, uint32_t sample, bool replay,
                   const ue_wrap::FVector& wanted, const ue_wrap::FRotator& facing);
void ObserveAim(void* launcher, bool wanted, const ue_wrap::FVector& target);
bool HoldForSpent(uint8_t shooter, uint32_t sample, const net::RpgRocketPose& pose);
void AfterSpent(uint8_t shooter, uint16_t seq);
}
