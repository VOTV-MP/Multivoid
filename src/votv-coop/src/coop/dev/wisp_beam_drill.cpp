// coop/dev/wisp_beam_drill.cpp -- see coop/dev/wisp_beam_drill.h.

#include "coop/dev/wisp_beam_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::dev::wisp_beam_drill {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;
using Clock = std::chrono::steady_clock;

constexpr const char* kTag = "wisp-beams";
constexpr const wchar_t* kWisp = L"killerwisp_C";
constexpr const wchar_t* kBeam[3] = {L"beam1_R", L"beam2_L", L"beam3_B"};
constexpr const wchar_t* kLimb[3] = {L"beamEnd_1_R", L"beamEnd_2_L", L"beamEnd_3_D"};
constexpr int kLooks = 300;
constexpr float kAtLimbCm = 60.f;    // a limb's way in the frame between the write and the look
constexpr float kAheadCm = 1500.f;
constexpr auto kBound = std::chrono::seconds(180);
constexpr auto kLookFor = std::chrono::milliseconds(500);

struct Run {
    bool over = false;
    ue_wrap::CachedObjRef wisp;
    Clock::time_point since{}, nextFind{};
    int looks = 0, at = 0, away = 0, unset = 0, unread = 0;
};
Run g_run;

void* Part(void* wisp, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(wisp), name);
    void* part = nullptr;
    if (off >= 0) std::memcpy(&part, static_cast<const uint8_t*>(wisp) + off, sizeof part);
    return part && R::IsLive(part) ? part : nullptr;
}

void Look(void* wisp, int i) {
    void* const beam = Part(wisp, kBeam[i]);
    void* const end = Part(wisp, kLimb[i]);
    FVector limb{};
    if (!beam || !end || !E::TryGetComponentLocation(end, limb)) { ++g_run.unread; return; }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(beam), L"GetBeamEndPoint"));
    if (!f.valid() || !f.Set<int32_t>(L"EmitterIndex", 0) || !ue_wrap::Call(beam, f)) { ++g_run.unread; return; }
    if (!f.Get<bool>(L"ReturnValue")) { ++g_run.unset; return; }
    const FVector at = f.Get<FVector>(L"OutEndPoint");
    const float x = at.X - limb.X, y = at.Y - limb.Y, z = at.Z - limb.Z;
    ++(std::sqrt(x * x + y * y + z * z) <= kAtLimbCm ? g_run.at : g_run.away);
}

void Invalid(const char* why) {
    g_run.over = true;
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
}

bool Make(void* me) {
    FVector at{};
    if (!E::TryGetActorLocation(me, at)) return false;
    void* const wisp = spawn_npc::SpawnAt(kWisp, {at.X + kAheadCm, at.Y, at.Z + 60.f});
    if (!wisp || !ue_wrap::field_io::WriteBoolProperty(wisp, L"harmless", true)) return false;
    g_run.wisp.Set(wisp);
    UE_LOGI("[WISP-BEAMS] host: a harmless killer wisp %.0f m away", static_cast<double>(kAheadCm / 100.f));
    return true;
}

void* Find() {
    for (void* o : R::FindObjectsByClass(kWisp))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return o;
    return nullptr;
}

void End(bool host) {
    g_run.over = true;
    const Run& r = g_run;
    if (host) {
        UE_LOGI("[WISP-BEAMS] host: %d ends at their limb, %d away from it, %d never set, %d unread", r.at, r.away, r.unset,
                r.unread);
        return;
    }
    const RV::Outcome outcome = r.unread                            ? RV::Outcome::Invalid
                                : r.at >= kLooks * 3 * 95 / 100 ? RV::Outcome::Pass
                                                                    : RV::Outcome::Fail;
    RV::Say(kTag, outcome, "slot %d: %d ends at their limb, %d away from it, %d never set, %d unread",
            static_cast<int>(coop::players::Registry::Get().LocalPeerId()), r.at, r.away, r.unset, r.unread);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::wisp_beam_drill);
    if (!s_on || g_run.over || !session || !session->connected()) return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host && !session->IsSlotWorldReady(1)) return;
    const auto now = Clock::now();
    if (g_run.since == Clock::time_point{}) {
        g_run.since = now;
        if (host && !Make(me)) return Invalid("the host's killer wisp was not made");
    }
    void* wisp = g_run.wisp.Get();
    if (!wisp) {
        if (host) return Invalid("the host's killer wisp went before it was measured");
        if (now - g_run.since > kBound) return Invalid("no killer wisp came");
        if (now < g_run.nextFind) return;
        g_run.nextFind = now + kLookFor;
        wisp = Find();
        if (!wisp) return;
        g_run.wisp.Set(wisp);
        return;  // its first frame has run by the next tick
    }
    for (int i = 0; i < 3; ++i) Look(wisp, i);
    if (++g_run.looks == kLooks) End(host);
}

void OnDisconnect() { g_run = Run{}; }

}  // namespace coop::dev::wisp_beam_drill
