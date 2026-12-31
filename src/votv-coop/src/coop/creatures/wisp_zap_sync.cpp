// coop/creatures/wisp_zap_sync.cpp -- see coop/creatures/wisp_zap_sync.h.
//
// 0.9.0n. hoelUfoAttack_C::ReceiveBeginPlay: Delay(0); with a valid `target` and no static object between the zap and the
// target's bounds origin, particleSystem.SetBeamTargetPoint(0, origin, 0), Delay(0.1), radialForce moved past the target
// and FireImpulse, then the target's ignite(30) and addDamage(25) through int_objects; Delay(0.5) hides it, and its
// thunder's OnAudioFinished destroys it.

#include "coop/creatures/wisp_zap_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/wisp_zap.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::wisp_zap_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;
namespace WZ = ue_wrap::wisp_zap;

UE_FACT_FN(kRowBeam, "wisp_zap_sync", L"ParticleSystemComponent", L"SetBeamTargetPoint", Declared);
UE_FACT_FN(kRowImpulse, "wisp_zap_sync", L"RadialForceComponent", L"FireImpulse", Declared);

std::atomic<N::Session*> g_session{nullptr};
bool g_beamHooked = false;
bool g_impulseHooked = false;
int32_t g_offPoint = -1;
bool g_haveFrom = false;
ue_wrap::FVector g_from{};
std::atomic<uint32_t> g_zaps{0};
std::atomic<uint32_t> g_cues{0};

constexpr float kWorldBound = 2.0e6f;   // a place past this is no place in the map

// [dev] wisp_zap_off, the wisp zap drill's red: the host counts its zaps' beams and sends none; a client shows none.
bool Off() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::wisp_zap_off);
    return s;
}

bool IsRole(N::Role r) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == r;
}

void Send(N::Session& s, uint32_t cue, const ue_wrap::FVector& at) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
}

// The zap's beam call, inside its BeginPlay. HOST: its place and the beam's end go to every client. CLIENT: the shown zap
// drew its beam, which is what the drill counts.
sg::Verdict OnBeamPre(void* /*component*/, void* source, const uint8_t* parms) {
    if (!parms || g_offPoint < 0) return sg::Verdict::Run;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || !WZ::IsZap(source)) return sg::Verdict::Run;
    if (s->role() != N::Role::Host) {
        const uint32_t n = ++g_zaps;
        if (n == 1 || (n & (n - 1)) == 0) UE_LOGI("wisp_zap: the host's zap drew its beam here (%u)", n);
        return sg::Verdict::Run;
    }
    ue_wrap::FVector from{}, to{};
    if (!ue_wrap::engine::TryGetActorLocation(source, from)) return sg::Verdict::Run;
    std::memcpy(&to, parms + g_offPoint, sizeof(to));
    if (!Off()) {
        Send(*s, kCueZapFrom, from);
        Send(*s, kCueZapTo, to);
    }
    const uint32_t n = ++g_zaps;
    if (n == 1 || (n & (n - 1)) == 0)
        UE_LOGI("wisp_zap: the host's zap from (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f) %s (%u)", from.X, from.Y,
                from.Z, to.X, to.Y, to.Z, Off() ? "not sent" : "sent", n);
    return sg::Verdict::Run;
}

// CLIENT: a shown zap's push is the host's zap's; physics bodies here are the host's to move.
sg::Verdict OnImpulsePre(void* /*component*/, void* source, const uint8_t* /*parms*/) {
    if (!IsRole(N::Role::Client) || !WZ::IsZap(source)) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

bool InWorld(const ue_wrap::FVector& v) {
    return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z) && std::fabs(v.X) < kWorldBound &&
           std::fabs(v.Y) < kWorldBound && std::fabs(v.Z) < kWorldBound;
}

// Both hooks go on at once, whatever the role: each callback reads the role, and a Func patch stays for the process.
void Hook() {
    if (!g_beamHooked) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeam);
        if (!fn) return;
        g_beamHooked = true;
        g_offPoint = R::FindParamOffset(fn.Fn(), L"NewTargetPoint");
        if (g_offPoint < 0 || !UH::InstallPreHook(fn, &OnBeamPre, /*armed=*/true))
            UE_LOGE("wisp_zap: SetBeamTargetPoint could not be hooked (point offset %d) -- a client sees no zap",
                    g_offPoint);
        else
            UE_LOGI("wisp_zap: the host's zaps are sent at their beam call");
    }
    if (!g_impulseHooked) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowImpulse);
        if (!fn) return;
        g_impulseHooked = true;
        if (!UH::InstallPreHook(fn, &OnImpulsePre, /*armed=*/true))
            UE_LOGE("wisp_zap: FireImpulse could not be hooked -- a shown zap pushes this machine's bodies");
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    Hook();
}

void Tick() {
    if (!g_beamHooked || !g_impulseHooked) Hook();
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueZapFrom && p.cueId != kCueZapTo) return false;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (!IsRole(N::Role::Client) || !InWorld(at)) {
        g_haveFrom = false;
        return true;
    }
    if (p.cueId == kCueZapFrom) {
        g_from = at;
        g_haveFrom = true;
        return true;
    }
    if (!g_haveFrom) return true;
    g_haveFrom = false;
    ++g_cues;
    if (!Off() && !WZ::SpawnShow(g_from, at)) UE_LOGW("wisp_zap: the host's zap could not be shown here");
    return true;
}

void OnDisconnect() {
    if (g_zaps) UE_LOGI("wisp_zap: session end -- %u zaps", g_zaps.load());
    g_haveFrom = false;
    g_zaps = 0;
    g_cues = 0;
    g_session.store(nullptr, std::memory_order_release);
}

uint32_t DevZapCount() { return g_zaps.load(); }

uint32_t DevCueCount() { return g_cues.load(); }

}  // namespace coop::wisp_zap_sync
