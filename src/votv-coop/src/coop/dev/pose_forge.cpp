// coop/dev/pose_forge.cpp -- see coop/dev/pose_forge.h.

#include "coop/dev/pose_forge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/log.h"

namespace coop::dev::pose_forge {
namespace {

constexpr float kUnderCm = -50000.f;  // 500 m down
constexpr float kAirCm = 5000.f;      // 50 m up

float g_liftCm = 0.f;  // added to the claimed height; 0 while no forgery is on. Game thread.

// By statements, not by `?:`: MSVC 19.51 leaves a static std::string empty when it is built from a conditional of two
// strings (C++20), and an empty kind claimed the air in every arm.
std::string ReadKind() {
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return "off";
    return coop::config::ResolveEnum(coop::config_registry::rows::helper_pose_forge);
}

}  // namespace

const std::string& Kind() {
    static const std::string kind = ReadKind();
    return kind;
}

bool Set(bool on) {
    if (on && Kind() == "off") return false;
    g_liftCm = !on ? 0.f : Kind() == "under" ? kUnderCm : kAirCm;
    if (on) UE_LOGW("pose_forge: DRILL -- '%s': this client now claims a height %+.0f cm from its own", Kind().c_str(), g_liftCm);
    return true;
}

const coop::net::PoseSnapshot& Claimed(const coop::net::PoseSnapshot& real) {
    if (g_liftCm == 0.f) return real;
    static coop::net::PoseSnapshot forged;
    forged = real;
    forged.z += g_liftCm;
    coop::net::DropBase(forged);  // a base offset would place the copy by the mover, not by the claim
    return forged;
}

}  // namespace coop::dev::pose_forge
