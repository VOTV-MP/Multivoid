// coop/world/easter_laser_show.cpp -- see coop/world/easter_laser_show.h.
//
// 0.9.0n. doohickeyLazer_C::shoot, which the red laser inherits: its sound and its beam emitter where it is, a line trace,
// SetBeamTargetPoint(3, hit or end), then the hit; off a surface it moves there, counts `reflections` down and shoots
// again 0.05 s later.

#include "coop/world/easter_laser_show.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/actors/red_laser.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::easter_laser_show {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace RL = ue_wrap::red_laser;
namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowBeam, "easter_laser_show", L"ParticleSystemComponent", L"SetBeamTargetPoint", Declared);

std::atomic<N::Session*> g_session{nullptr};
bool g_hooked = false;
int32_t g_offPoint = -1;
bool g_haveFrom = false;
ue_wrap::FVector g_from{};
uint32_t g_shots = 0;   // the host's sent, a client's shown
uint32_t g_unshown = 0; // CLIENT: the shots that could not be shown
uint32_t g_fired = 0;   // the host's first segments, held or not
bool g_devHeld = false; // the host's send held back by a drill

constexpr float kWorldBound = 2.0e6f;   // a place past this is no place in the map

bool IsRole(N::Role r) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == r;
}

// A shot is counted and said at each doubling: the bunny shoots several times a second while it attacks.
void Count(const char* what) {
    if (const uint32_t n = ++g_shots; (n & (n - 1)) == 0) UE_LOGI("easter_laser: a shot's beam %s (%u)", what, n);
}

void Send(N::Session& s, uint32_t cue, const ue_wrap::FVector& at) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
}

// The laser's beam call, inside its shot: its actor still stands where the segment starts.
sg::Verdict OnBeamPre(void* /*component*/, void* source, const uint8_t* parms) {
    if (!parms || g_offPoint < 0) return sg::Verdict::Run;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != N::Role::Host || !RL::IsLaser(source) || !RL::FirstSegment(source))
        return sg::Verdict::Run;
    ue_wrap::FVector from{}, to{};
    if (!ue_wrap::engine::TryGetActorLocation(source, from)) return sg::Verdict::Run;
    std::memcpy(&to, parms + g_offPoint, sizeof(to));
    ++g_fired;
    if (g_devHeld) return sg::Verdict::Run;
    Send(*s, kCueLaserFrom, from);
    Send(*s, kCueLaserTo, to);
    Count("sent");
    return sg::Verdict::Run;
}

bool InWorld(const ue_wrap::FVector& v) {
    return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z) && std::fabs(v.X) < kWorldBound &&
           std::fabs(v.Y) < kWorldBound && std::fabs(v.Z) < kWorldBound;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_hooked) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeam);
    if (!fn) return;
    g_hooked = true;
    g_offPoint = R::FindParamOffset(fn.Fn(), L"NewTargetPoint");
    if (g_offPoint < 0 || !UH::InstallPreHook(fn, &OnBeamPre, /*armed=*/true))
        UE_LOGE("easter_laser: SetBeamTargetPoint could not be hooked (point offset %d) -- a client sees no laser",
                g_offPoint);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueLaserFrom && p.cueId != kCueLaserTo) return false;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (!IsRole(N::Role::Client) || !InWorld(at)) {
        g_haveFrom = false;
        return true;
    }
    if (p.cueId == kCueLaserFrom) {
        g_from = at;
        g_haveFrom = true;
        return true;
    }
    if (!g_haveFrom) return true;
    g_haveFrom = false;
    if (RL::Show(coop::players::Registry::Get().Local(), g_from, at)) Count("shown");
    else if (const uint32_t n = ++g_unshown; (n & (n - 1)) == 0) UE_LOGW("easter_laser: the host's laser could not be shown here (%u)", n);
    return true;
}

void OnDisconnect() {
    g_haveFrom = false;
    g_shots = 0;
    g_unshown = 0;
    g_fired = 0;
    g_devHeld = false;
    g_session.store(nullptr, std::memory_order_release);
}

void DevHold(bool held) { g_devHeld = held; }
uint32_t DevFired() { return g_fired; }
uint32_t DevShown() { return IsRole(N::Role::Client) ? g_shots : 0; }

}  // namespace coop::easter_laser_show
