// coop/dev/car_charger_drill.cpp -- see coop/dev/car_charger_drill.h.

#include "coop/dev/car_charger_drill.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/prop_act_car_charger.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::dev::car_charger_drill {
namespace {

namespace CH = coop::prop_act_car_charger;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr uint64_t kBoundMs = 30000;   // a step that ends on no event fails after this
constexpr uint64_t kStandMs = 1500;    // the client's body stands by the charger this long first, so its pose has crossed
constexpr float kHalf = 50.f;
constexpr float kNearlyFull = 99.95f;  // the game adds a sixtieth a second
constexpr uint8_t kDrag = 7;           // the game's action on a clip
constexpr int kRed = 0, kBlue = 1;
constexpr uint32_t kClipDone = 1, kFullSeen = 2;   // the client's markers; the host's is the charger's element id

enum class St { Start, Named, Stand, Clip, Charge, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0;
uint32_t g_eid = 0;
bool g_enabled = false;
ue_wrap::CachedObjRef g_charger, g_battery;   // HOST: the props it stood

uint64_t Now() { return ::GetTickCount64(); }

void Go(St s) {
    g_st = s;
    g_at = Now();
}

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("car_charger", o, "%s", why);
    Go(St::Done);
}

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Fail, why);
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::car_charger_drill);
    return on;
}

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

float Charge(void* battery) {
    const float* const at = Field<float>(battery, L"battery");
    return at ? *at : -1.f;
}

// The player's drag of `clip` and its release over the battery's pin of the clip's own colour, by the game's two bodies.
bool PutClip(void* charger, void* me, void* battery, int clip) {
    bool* const looking = Field<bool>(charger, L"lookingAt_red");
    void** const actor = Field<void*>(me, L"lookAtActor");
    void** const component = Field<void*>(me, L"lookAtComponent");
    void** const pin = Field<void*>(battery, clip == kRed ? L"coll_R" : L"coll_B");
    if (!looking || !actor || !component || !pin || !*pin) return false;
    *looking = clip == kRed;
    if (!coop::prop_act_run::RunAction(charger, kDrag, me)) return false;
    void* const wasActor = *actor;
    void* const wasComponent = *component;
    *actor = battery;
    *component = *pin;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(charger), L"used"));
    const bool ran = f.valid() && f.Set<bool>(L"pressed", false) && ue_wrap::Call(charger, f);
    *actor = wasActor;
    *component = wasComponent;
    return ran;
}

uint32_t Markers() { return DM::Count(DM::Tag::kCarCharger) - g_markBase; }

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    void* const c = g_charger.Get();
    void* const b = g_battery.Get();
    if (g_st != St::Start && g_st != St::Done && (!c || !b)) return Verdict(RV::Outcome::Invalid, "the host's props left its world");
    bool red = false;
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return;
        ue_wrap::FVector at{};
        // Before the client's body: a client moved to the host's side is taken for a clipped player, and the game sends it to
        // another map.
        coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(1);
        void* const body = guest ? guest->GetActor() : nullptr;
        if (!body || !E::TryGetActorLocation(body, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(body);
        namespace CD = coop::dev::coffee_drill::detail;
        g_charger.Set(CD::SpawnProp(L"prop_carBatteryCharger_C", {at.X + f.X * 120.f, at.Y + f.Y * 120.f, at.Z}, nullptr));
        g_battery.Set(CD::SpawnProp(L"prop_atvcarbattery_C", {at.X + f.X * 120.f - f.Y * 70.f, at.Y + f.Y * 120.f + f.X * 70.f, at.Z}, nullptr));
        float* const charge = Field<float>(g_battery.Get(), L"battery");
        if (!g_charger.Get() || !charge) return Verdict(RV::Outcome::Invalid, "the charger or the battery did not spawn");
        *charge = kHalf;
        Go(St::Named);
        return;
    }
    case St::Named: {
        const auto& reg = coop::element::Registry::Get();
        const coop::element::ElementId e = reg.EidForActor(c);
        if (e == coop::element::kInvalidId || reg.EidForActor(b) == coop::element::kInvalidId) return Late("the props took no element id");
        if (!PutClip(c, me, b, kBlue) || CH::ClipBattery(c, kBlue, red) != b || red)
            return Verdict(RV::Outcome::Invalid, "the host's own clip did not go on");
        g_eid = static_cast<uint32_t>(e);
        DM::Send(s, DM::Tag::kCarCharger, g_eid);
        UE_LOGI("[CAR-CHARGER] the host stood charger eid %u, the blue clip on, the battery at %.1f", g_eid, Charge(b));
        Go(St::Clip);
        return;
    }
    case St::Clip: {
        if (Markers() < 1) return Late("the client did not put its clip on");
        if (CH::ClipBattery(c, kRed, red) != b || !red) return Late("the client's clip is not on the host's battery");
        ue_wrap::ParamFrame plug(R::FindDispatchFunctionCached(R::ClassOf(c), L"cordPlugged"));
        *Field<float>(b, L"battery") = kNearlyFull;
        if (!plug.valid() || !ue_wrap::Call(c, plug)) return Verdict(RV::Outcome::Invalid, "the host's charger could not be powered");
        UE_LOGI("[CAR-CHARGER] the client's clip is on the host's battery; powered at %.2f", Charge(b));
        Go(St::Charge);
        return;
    }
    case St::Charge:
        if (Markers() < 2) return Late("the client never saw the battery full");
        return Verdict(RV::Outcome::Pass, "a clip of each peer and the charge show on both");
    default:
        return;
    }
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    void* const c = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    if ((g_st == St::Stand || g_st == St::Clip || g_st == St::Charge) && !c)
        return Verdict(RV::Outcome::Invalid, "the client's charger left its world");
    bool red = false;
    void* const b = c ? CH::ClipBattery(c, kBlue, red) : nullptr;
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = DM::Last(DM::Tag::kCarCharger);
        Go(St::Named);
        return;
    case St::Named: {
        if (!b || red || std::fabs(Charge(b) - kHalf) > 1.f)
            return Late("the host's clip and the battery's charge do not show on the client");
        UE_LOGI("[CAR-CHARGER] the client sees the host's clip, the battery at %.1f", Charge(b));
        Go(St::Stand);
        return;
    }
    case St::Stand:
        if (Now() - g_at < kStandMs) return;
        if (!b || !PutClip(c, me, b, kRed) || CH::ClipBattery(c, kRed, red) != b)
            return Verdict(RV::Outcome::Invalid, "the client's own clip did not go on");
        DM::Send(s, DM::Tag::kCarCharger, kClipDone);
        Go(St::Charge);
        return;
    case St::Charge:
        if (!b || Charge(b) < 100.f) return Late("the battery does not charge on the client");
        UE_LOGI("[CAR-CHARGER] the client sees the battery full");
        DM::Send(s, DM::Tag::kCarCharger, kFullSeen);
        Go(St::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kCarCharger);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_st = St::Start;
    g_eid = 0;
    g_charger.Set(nullptr);
    g_battery.Set(nullptr);
}

}  // namespace coop::dev::car_charger_drill
