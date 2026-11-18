// coop/dev/building_state_drill.cpp -- the building state drill's setting, arming and shared reads; see
// coop/dev/building_state_drill.h. The host's legs are in building_state_drill_host.cpp, the clients' in
// building_state_drill_client.cpp.

#include "coop/dev/building_state_drill.h"

#include "coop/building/building_state.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "building_state_drill_detail.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace coop::dev::building_state_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace E  = ue_wrap::engine;

bool g_tried = false;   // PS::Begin ran
bool g_done = false;
bool g_armedSaid = false;

float YawDiff(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::building_state_drill);
        if (v == "green") return Arm::Green;
        if (v == "birth_off") return Arm::BirthOff;
        if (v == "xform_off") return Arm::XformOff;
        if (v == "record_off") return Arm::RecordOff;
        if (v == "crack_off") return Arm::CrackOff;
        if (v == "inert_off") return Arm::InertOff;
        if (v == "destroy_off") return Arm::DestroyOff;
        if (v == "replay_state_off") return Arm::ReplayStateOff;
        if (v == "swap_destroy_off") return Arm::SwapDestroyOff;
        if (v == "dupe_on_rejoin") return Arm::DupeOnRejoin;
        return Arm::Off;
    }();
    return arm;
}

bool SkipsAdoption() { return CurrentArm() == Arm::DupeOnRejoin && detail::IsRejoined(); }

namespace detail {

bool Done() { return g_done; }
void Finish() { g_done = true; }

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

bool IsRejoined() {
    static const bool second = coop::config::ReadEnv("VOTVCOOP_BUILDING_STATE_REJOIN") == "1";
    return second;
}

bool ReadPose(void* actor, Pose& out) {
    ue_wrap::FRotator rot;
    if (!actor || !E::TryGetActorLocation(actor, out.loc) || !E::TryGetActorRotation(actor, rot)) return false;
    out.yaw = rot.Yaw;
    out.scale = E::GetActorScale3D(actor);
    return true;
}

std::string PoseDiff(const Pose& have, const coop::building_state::Mark& want) {
    char buf[200];
    const float dx = have.loc.X - want.loc[0], dy = have.loc.Y - want.loc[1], dz = have.loc.Z - want.loc[2];
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > 1.f) {
        std::snprintf(buf, sizeof(buf), "location (%.2f,%.2f,%.2f) is not the host's (%.2f,%.2f,%.2f)",
                      static_cast<double>(have.loc.X), static_cast<double>(have.loc.Y), static_cast<double>(have.loc.Z),
                      static_cast<double>(want.loc[0]), static_cast<double>(want.loc[1]), static_cast<double>(want.loc[2]));
        return buf;
    }
    if (YawDiff(have.yaw, want.yaw) > 0.5f) {
        std::snprintf(buf, sizeof(buf), "yaw %.2f is not the host's %.2f", static_cast<double>(have.yaw),
                      static_cast<double>(want.yaw));
        return buf;
    }
    if (std::fabs(have.scale.X - want.scale[0]) > 1e-4f || std::fabs(have.scale.Y - want.scale[1]) > 1e-4f ||
        std::fabs(have.scale.Z - want.scale[2]) > 1e-4f) {
        std::snprintf(buf, sizeof(buf), "scale (%.4f,%.4f,%.4f) is not the host's (%.4f,%.4f,%.4f)",
                      static_cast<double>(have.scale.X), static_cast<double>(have.scale.Y), static_cast<double>(have.scale.Z),
                      static_cast<double>(want.scale[0]), static_cast<double>(want.scale[1]),
                      static_cast<double>(want.scale[2]));
        return buf;
    }
    return std::string();
}

}  // namespace detail

void Init() {
    if (CurrentArm() == Arm::Off || g_tried) return;
    g_tried = true;
    if (!PS::Begin(detail::kTag)) {  // says its own INVALID line
        g_done = true;
        return;
    }
    coop::building_state::SetMarkReceiver(&detail::ClientOnMark);
    UE_LOGI("building-state: signal clock started, dir='%s'", PS::Dir().c_str());
}

void NoteCaptured(int slot) {
    if (CurrentArm() == Arm::Off || !g_tried || g_done) return;
    detail::HostNoteCaptured(slot);
}

void Tick(coop::net::Session& session) {
    if (CurrentArm() == Arm::Off || g_done) return;
    if (!ue_wrap::world_identity::CurrentWorld() ||
        ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay)
        return;
    if (!session.running()) return;
    if (!g_armedSaid) {
        g_armedSaid = true;
        UE_LOGI("building-state: armed role=%s rejoined=%d", session.role() == coop::net::Role::Host ? "host" : "client",
                detail::IsRejoined() ? 1 : 0);
    }
    if (session.role() == coop::net::Role::Host) detail::HostTick(session);
    else detail::ClientTick(session);
}

}  // namespace coop::dev::building_state_drill
