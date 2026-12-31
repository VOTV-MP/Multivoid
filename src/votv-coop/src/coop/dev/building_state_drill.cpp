// coop/dev/building_state_drill.cpp -- the building state drill's setting, arming and shared reads; see
// coop/dev/building_state_drill.h. The host's legs are in building_state_drill_host.cpp, the clients' in
// building_state_drill_client.cpp, the rug arm's in building_state_drill_rug_host.cpp and _client.cpp.

#include "coop/dev/building_state_drill.h"

#include "coop/building/building_birth.h"
#include "coop/building/building_state.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "building_state_drill_detail.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace E  = ue_wrap::engine;

bool g_tried = false;   // PS::Begin ran
bool g_done = false;
bool g_armedSaid = false;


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
        if (v == "client_build_off") return Arm::ClientBuildOff;
        if (v == "build_hint_off") return Arm::BuildHintOff;
        if (v == "poster") return Arm::Poster;
        if (v == "poster_case_off") return Arm::PosterCaseOff;
        if (v == "rug") return Arm::Rug;
        if (v == "rug_birth_off") return Arm::RugBirthOff;
        if (v == "rug_inert_off") return Arm::RugInertOff;
        if (v == "rug_replay_off") return Arm::RugReplayOff;
        if (v == "rug_alone") return Arm::RugAlone;
        if (v == "hit_off") return Arm::HitOff;
        if (v == "wall_hit") return Arm::WallHit;
        if (v == "wall_hit_end") return Arm::WallHitEnd;
        if (v == "wall_hit_far") return Arm::WallHitFar;
        if (v == "wall_hit_air") return Arm::WallHitAir;
        if (v == "nail") return Arm::Nail;
        if (v == "nail_birth_off") return Arm::NailBirthOff;
        if (v == "nail_unconstrain_off") return Arm::NailUnconstrainOff;
        if (v == "nail_attach_off") return Arm::NailAttachOff;
        if (v == "nail_state_off") return Arm::NailStateOff;
        if (v == "nail_inert_off") return Arm::NailInertOff;
        if (v == "nail_dcancel_off") return Arm::NailDcancelOff;
        if (v == "nail_destroy_off") return Arm::NailDestroyOff;
        if (v == "nail_pin_break") return Arm::NailPinBreak;
        if (v == "nail_hold_off") return Arm::NailHoldOff;
        if (v == "nail_replay_state_off") return Arm::NailReplayStateOff;
        if (v == "nail_hit") return Arm::NailHit;
        if (v == "nail_hit_wall") return Arm::NailHitWall;
        if (v == "nail_hit_off") return Arm::NailHitOff;
        if (v == "nail_hit_single") return Arm::NailHitSingle;
        if (v == "nail_hit_far") return Arm::NailHitFar;
        if (v == "nail_hit_air") return Arm::NailHitAir;
        if (v == "nail_guard") return Arm::NailGuard;
        if (v == "nail_guard_host") return Arm::NailGuardHost;
        if (v == "nail_guard_off") return Arm::NailGuardOff;
        if (v == "nail_guard_swing_off") return Arm::NailGuardSwingOff;
        if (v == "nail_guard_hold_off") return Arm::NailGuardHoldOff;
        return Arm::Off;
    }();
    return arm;
}

bool IsNailArm() { return CurrentArm() >= Arm::Nail && CurrentArm() < Arm::Count; }

bool IsNailGuardArm() { return CurrentArm() >= Arm::NailGuard && CurrentArm() <= Arm::NailGuardHoldOff; }

bool IsHitArm() { return CurrentArm() >= Arm::HitOff && CurrentArm() <= Arm::WallHitAir; }

bool SkipsAdoption() { return CurrentArm() == Arm::DupeOnRejoin && detail::IsRejoined(); }

namespace detail {

bool IsNailHitArm() { return CurrentArm() >= Arm::NailHit && CurrentArm() <= Arm::NailHitAir; }

const char* ArmName() {
    switch (CurrentArm()) {
    case Arm::NailHitWall: return "nail_hit_wall";
    case Arm::NailHitOff: return "nail_hit_off";
    case Arm::NailHitSingle: return "nail_hit_single";
    case Arm::NailHitFar: return "nail_hit_far";
    case Arm::NailHitAir: return "nail_hit_air";
    default: return "nail_hit";
    }
}

bool IsForgeFarArm() { return CurrentArm() == Arm::WallHitFar || CurrentArm() == Arm::NailHitFar; }

bool IsForgeArm() { return IsForgeFarArm() || CurrentArm() == Arm::WallHitAir || CurrentArm() == Arm::NailHitAir; }

// The two h8 reds skip no send, so they too are judged as the green is.
bool IsGreenArm() {
    const Arm a = CurrentArm();
    return a == Arm::Green || a == Arm::Nail || a == Arm::ClientBuildOff || a == Arm::BuildHintOff ||
           a == Arm::Poster || a == Arm::Rug || a == Arm::RugAlone || IsHitArm() || IsNailHitArm() ||
           a == Arm::NailGuard || a == Arm::NailGuardHost;
}

bool IsRugArm() { return CurrentArm() >= Arm::Rug && CurrentArm() <= Arm::RugAlone; }

bool IsPosterArm() {
    const Arm a = CurrentArm();
    return a == Arm::Poster || a == Arm::PosterCaseOff;
}

uint32_t EidOf(void* actor) {
    if (!actor) return 0;
    const coop::element::ElementId id = coop::element::Registry::Get().EidForActor(actor);
    return id == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(id);
}

namespace {
// What the lane's send point said since the last act, in order: an op and the id it was for.
using SendOutcome = coop::building_birth::dev::SendOutcome;
struct Sent {
    uint8_t     op;
    uint32_t    eid;
    SendOutcome outcome;
};
std::vector<Sent> g_sent;
void OnSent(uint8_t op, uint32_t eid, SendOutcome outcome) { g_sent.push_back(Sent{op, eid, outcome}); }
}  // namespace

void WatchSends() {
    if (coop::building_birth::dev::SentHook() != &OnSent) coop::building_birth::dev::SentHook() = &OnSent;
}

void ForgetSends() { g_sent.clear(); }

bool HasSent(uint8_t op, uint32_t eid) {
    for (const Sent& s : g_sent) {
        if (s.op != op || s.eid != eid) continue;
        // A piece the lane could not write is the lane's defect in every arm; a link that refused it leaves no client told.
        if (s.outcome == SendOutcome::NotWritten)
            End(coop::rig_verdict::Outcome::Fail, "the host did not write the lane's op %u for eid=%u, so no client hears of it",
                static_cast<unsigned>(op), eid);
        else if (s.outcome == SendOutcome::Refused && IsGreenArm())
            End(coop::rig_verdict::Outcome::Invalid, "the lane's op %u for eid=%u was refused by the transport, so no client was told",
                static_cast<unsigned>(op), eid);
        return !Done();
    }
    return false;
}

float AngleDiff(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

std::string Named(const char* base) {
    return std::string(base) + "-" + std::to_string(coop::players::Registry::Get().LocalPeerId());
}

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
    if (AngleDiff(have.yaw, want.yaw) > 0.5f) {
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
    if (detail::IsRugArm()) detail::rug::HostNoteCaptured(slot);
    else if (IsNailArm()) detail::nail::HostNoteCaptured(slot);
    else if (!IsHitArm()) detail::HostNoteCaptured(slot);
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
    if (session.role() == coop::net::Role::Host) {
        if (detail::IsRugArm()) detail::rug::HostTick(session);
        else if (IsNailArm()) detail::nail::HostTick(session);
        else if (IsHitArm()) detail::hit::HostTick(session);
        else detail::HostTick(session);
    } else {
        detail::ClientTick(session);
    }
}

}  // namespace coop::dev::building_state_drill
