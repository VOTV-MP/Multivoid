// coop/dev/laptop_part_drill_detail.h -- [dev] what the laptop part drill's files share: the mode, the cable measure, the
// resting layout's check after each leg, and the join, park and far arms (laptop_part_drill_arms.cpp).

#pragma once

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/laptop.h"

#include <optional>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::laptop_part_drill::detail {

inline constexpr char kTag[] = "laptop_part_drill";
inline constexpr float kCableToleranceCm = 25.f;
inline constexpr float kLayoutToleranceCm = 25.f;

const std::string& Mode();

struct CableMeasure {
    ue_wrap::FVector mount{};
    float limit = 0.f;
    float length = 0.f;
};
// The cable of `part` as the joint stands on this peer: its mount, its authored limit and its present length.
bool MeasureCable(ue_wrap::laptop::EquipmentPart part, CableMeasure& out);

// HOST: the pose stream has ended and every part's body rests.
bool HostRestReady();
// HOST: the resting layout as text for the other peers, then a marker (drill_marker kLaptopParts, `token`) behind the
// lane's last layout, to every client or to one slot.
void SendRest(net::Session& session, int leg, uint32_t token, int slot = -1);
// CLIENT: the judgement of this peer's copies against the host's resting layout once the marker `token` has landed (each
// within kLayoutToleranceCm, each cable within its limit), or nothing while it has not. `why` says the cause.
std::optional<rig_verdict::Outcome> ClientRestCheck(int leg, uint32_t token, const char*& why);

// The join, park and far arms. True when the mode is one of them (the legs then do not run). Game thread.
bool ArmsTick(net::Session& session);
void ArmsReset();

}  // namespace coop::dev::laptop_part_drill::detail
