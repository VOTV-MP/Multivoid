// coop/dev/far_double_drill.cpp -- see coop/dev/far_double_drill.h.

#include "coop/dev/far_double_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/net/session.h"
#include "coop/player/far_double.h"
#include "coop/player/players_registry.h"
#include "coop/player/slot_state.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace coop::dev::far_double_drill {
namespace {

namespace FD = coop::far_double;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr ULONGLONG kSettleMs = 15000, kBoundMs = 240000;
constexpr FVector kHostAt{-535.f, 310.f, 6665.f};      // the base's door
constexpr FVector kClientOver{38400.f, 19000.f, 18500.f};   // over the ground by a transformer, in the open

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::far_double_drill);
    return mode;
}

int       g_step = 0, g_failed = 0;
ULONGLONG g_start = 0, g_at = 0, g_from = 0;

void Judge(bool ok, const char* step, const std::string& saw = {}) {
    if (!ok) ++g_failed;
    UE_LOGI("far-double-drill: %s %s%s%s", ok ? "ok" : "FAIL", step, saw.empty() ? "" : ": ", saw.c_str());
}

void* Me() { return coop::players::Registry::Get().Local(); }

float Away(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }

void Face(const FVector& at) { E::SetControlRotation(E::GetController(Me()), coop::director::LookAt(E::GetCameraLocation(), at)); }
// The other way from it.
void FaceAway(const FVector& at) {
    const FVector eye = E::GetCameraLocation();
    Face({2.f * eye.X - at.X, 2.f * eye.Y - at.Y, eye.Z});
}

float OffView(const FVector& at) {
    const float to = coop::director::LookAt(E::GetCameraLocation(), at).Yaw, d = std::fabs(std::fmod(to - E::GetCameraRotation().Yaw, 360.f));
    return d > 180.f ? 360.f - d : d;
}

void Next(ULONGLONG wait) {
    ++g_step;
    g_from = ::GetTickCount64();
    g_at = g_from + wait;
}

bool HostStep() {
    switch (g_step) {
    case 0:
        if (E::TeleportTo(Me(), kHostAt, ue_wrap::FRotator{})) Next(6000);
        return false;
    case 1:
    case 2: {
        FVector friendAt{};
        if (!coop::slot_state::About(1, friendAt) || Away(friendAt, kHostAt) < 8000.f) return false;
        Judge(FD::DrillSend(1, coop::slot_state::Mine()), "the host orders its double");
        Next(40000);
        return false;
    }
    default:
        return true;
    }
}

FVector g_place{};

bool ClientStep() {
    const FD::Tally t = FD::DrillTally();
    const ULONGLONG inStep = ::GetTickCount64() - g_from;
    FVector at{};
    const bool stands = FD::DrillPlace(at);
    switch (g_step) {
    case 0:
        if (ue_wrap::trace::Hit ground; ue_wrap::trace::CapsuleDrop(Me(), kClientOver, 36.f, 92.f, 4000.f, nullptr, 0, &ground) &&
                                        ground.blocked && !ground.startInside &&
                                        E::TeleportTo(Me(), {kClientOver.X, kClientOver.Y, kClientOver.Z - ground.distance + 4.f}, ue_wrap::FRotator{}))
            Next(0);
        return false;
    case 1:
    case 5: {
        if (!stands) return false;
        FVector me{}, host{};
        g_place = at;
        coop::slot_state::PlaceOf(coop::slot_state::Mine(), me);
        coop::slot_state::PlaceOf(0, host);
        Judge(t.stood == (g_step == 1 ? 1 : 2), "the host's double stands");
        Judge(Away(me, at) > 5000.f && Away(me, at) < 11000.f && Away(host, at) > 6000.f, "far off, and far from the host",
              std::to_string(Away(me, at) / 100.f) + " m");
        Judge(OffView(at) > 60.f, "not in the picture when it came", std::to_string(OffView(at)) + " degrees off");
        Face(at);
        Next(1500);
        return false;
    }
    case 2:
        Judge(stands && OffView(g_place) < 5.f, "it stays while it is looked at", std::to_string(OffView(g_place)) + " degrees off");
        FaceAway(g_place);
        Next(1500);
        return false;
    case 3:
        Judge(!stands && t.seen == 1, "it goes when the look leaves it");
        Next(0);
        return false;
    case 4:
        // The host's second comes in its own time.
        Next(0);
        return false;
    case 6:
        if (stands && inStep < 12000) {
            Face(g_place);
            return false;
        }
        Judge(!stands && t.seen == 2 && inStep > 4500 && inStep < 9500, "a look held on it makes it go, no sooner",
              std::to_string(inStep) + " ms");
        return true;
    default:
        return true;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static bool sDone = false;
    if (Mode() == "off" || sDone || !session || !session->running() || !Me()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady()) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_start) {
        g_start = now;
        g_at = now + kSettleMs;
    }
    if (now < g_at) return;
    const bool late = now - g_start > kBoundMs;
    if (!late && !(host ? HostStep() : ClientStep())) return;
    sDone = true;
    const bool failed = g_failed > 0 || (late && g_step > 0);   // what never came
    RV::Say(host ? "far-double-host" : "far-double", failed ? RV::Outcome::Fail : late ? RV::Outcome::Invalid : RV::Outcome::Pass,
            "%d failed, at step %d", g_failed, g_step);
}

}  // namespace coop::dev::far_double_drill
