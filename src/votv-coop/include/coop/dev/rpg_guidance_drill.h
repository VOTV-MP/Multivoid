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
