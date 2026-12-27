// coop/dev/charger_drill.cpp -- see coop/dev/charger_drill.h.

#include "coop/dev/charger_drill.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_act_charger.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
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

namespace coop::dev::charger_drill {
namespace {

namespace CH = coop::prop_act_charger;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr uint64_t kBoundMs = 30000;   // a step that ends on no event fails after this
constexpr uint64_t kStandMs = 1500;    // the client's body stands by the charger this long first, so its pose has crossed
constexpr uint64_t kAgainMs = 1000;    // the client presses again this often
constexpr float kPut = 40.f;           // the charge of the client's accumulator
constexpr float kNearlyFull = 97.f;
constexpr int kMine = 0, kHosts = 3;   // the slot the client fills, and the one the host does
enum Word : uint32_t { kPutDone = 1, kTakeDone, kFullSeen };   // the client's markers; the host's is the charger's element id

enum class St { Start, Named, Stand, Put, Take, Charge, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint64_t g_pressed = 0;            // CLIENT: its last press for the take
uint32_t g_markBase = 0;
uint32_t g_eid = 0;
bool g_enabled = false;
ue_wrap::CachedObjRef g_charger;   // HOST: the charger it stood

uint64_t Now() { return ::GetTickCount64(); }

void Go(St s) {
    g_st = s;
    g_at = Now();
}

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("charger", o, "%s", why);
    Go(St::Done);
}

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Fail, why);
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::charger_drill);
    return on;
}

float Slot(void* charger, int i) {
    float slots[CH::kSlots];
    return charger && CH::ReadSlots(charger, slots) ? slots[i] : -2.f;
}

// The use key's press with `slot` under the player's eye.
bool Press(void* charger, void* me, int slot) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(charger), L"lookingAt");
    if (off < 0) return false;
    const int32_t at = slot;
    std::memcpy(static_cast<char*>(charger) + off, &at, sizeof(at));
    return coop::prop_act_run::RunAction(charger, 4, me);
}

// An accumulator of `charge` in the local hand.
bool Hold(float charge) {
    if (!drill_hand::TakeIntoHandNow(L"batt_a", L"prop_batts_acc_C")) return false;
    void* const held = coop::hand_item::LocalHandActor();
    const int32_t off = held ? R::FindPropertyOffset(R::ClassOf(held), L"energy") : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<char*>(held) + off, &charge, sizeof(charge));
    return true;
}

uint32_t Markers() { return DM::Count(DM::Tag::kCharger) - g_markBase; }
uint32_t Token() { return DM::Last(DM::Tag::kCharger); }

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    void* const c = g_charger.Get();
    if (g_st != St::Start && g_st != St::Done && !c) return Verdict(RV::Outcome::Invalid, "the host's charger left its world");
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return;
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(me);
        g_charger.Set(coop::dev::coffee_drill::detail::SpawnProp(L"prop_batteryCharger_C", {at.X + f.X * 120.f, at.Y + f.Y * 120.f, at.Z}, nullptr));
        if (!g_charger.Get()) return Verdict(RV::Outcome::Invalid, "the charger did not spawn");
        Go(St::Named);
        return;
    }
    case St::Named: {
        const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(c);
        if (e == coop::element::kInvalidId) return Late("the charger took no element id");
        if (!Hold(75.f) || !Press(c, me, kHosts) || Slot(c, kHosts) < 0.f)
            return Verdict(RV::Outcome::Invalid, "the host's own battery did not go in");
        g_eid = static_cast<uint32_t>(e);
        DM::Send(s, DM::Tag::kCharger, g_eid);
        UE_LOGI("[CHARGER] the host stood charger eid %u, slot 4 at %.0f", g_eid, Slot(c, kHosts));
        Go(St::Put);
        return;
    }
    case St::Put:
        if (Markers() < 1) return Late("the client did not put its battery in");
        UE_LOGI("[CHARGER] after the client's put the host's slot 1 is %.1f, slot 4 %.1f", Slot(c, kMine), Slot(c, kHosts));
        if (std::fabs(Slot(c, kMine) - kPut) > 1.f) return Verdict(RV::Outcome::Fail, "the client's battery is not in the host's charger");
        Go(St::Take);
        return;
    case St::Take: {
        if (Markers() < 2) return Late("the client did not take the host's battery");
        UE_LOGI("[CHARGER] after the client's take the host's slot 1 is %.1f, slot 4 %.1f", Slot(c, kMine), Slot(c, kHosts));
        if (Slot(c, kHosts) >= 0.f) return Verdict(RV::Outcome::Fail, "the battery the client took is still in the host's charger");
        const float slots[CH::kSlots] = {kNearlyFull, -1.f, -1.f, -1.f};
        uint8_t bytes[sizeof(slots)];
        std::memcpy(bytes, slots, sizeof(slots));
        ue_wrap::ParamFrame plug(R::FindDispatchFunctionCached(R::ClassOf(c), L"cordPlugged"));
        if (!coop::prop_act_state::dev::Seed(c, bytes, sizeof(bytes)) || !plug.valid() || !ue_wrap::Call(c, plug))
            return Verdict(RV::Outcome::Invalid, "the host's charger could not be powered");
        Go(St::Charge);
        return;
    }
    case St::Charge:
        if (Markers() < 3) return Late("the client never saw the battery charged");
        return Verdict(RV::Outcome::Pass, "a put, a take and the charging show on both peers");
    default:
        return;
    }
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    void* const c = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    if (g_st != St::Start && g_st != St::Named && g_st != St::Done && !c)
        return Verdict(RV::Outcome::Invalid, "the client's charger left its world");
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = Token();
        Go(St::Named);
        return;
    case St::Named: {
        ue_wrap::FVector at{};
        if (!c || Slot(c, kHosts) < 0.f || !E::TryGetActorLocation(c, at)) return Late("the host's battery does not show on the client");
        UE_LOGI("[CHARGER] the client sees the host's battery at %.1f", Slot(c, kHosts));
        E::SetActorLocation(me, {at.X, at.Y + 60.f, at.Z + 60.f});
        Go(St::Stand);
        return;
    }
    case St::Stand:
        if (Now() - g_at < kStandMs) return;
        if (!Hold(kPut) || !Press(c, me, kMine)) return Verdict(RV::Outcome::Invalid, "the client could not press the charger");
        Go(St::Put);
        return;
    case St::Put:
        if (Slot(c, kMine) < 0.f) return Late("the client's battery did not go in on its own copy");
        UE_LOGI("[CHARGER] the client's battery is in at %.1f; its hand %s", Slot(c, kMine),
                coop::hand_item::LocalHandActor() ? "still holds one" : "is empty");
        DM::Send(s, DM::Tag::kCharger, kPutDone);
        g_pressed = Now();
        if (!Press(c, me, kHosts)) return Verdict(RV::Outcome::Invalid, "the client could not press the charger again");
        Go(St::Take);
        return;
    case St::Take:
        if (Slot(c, kHosts) >= 0.f) {
            // One ask is open at a time: a press that met the put's own round trip did nothing, and the player presses again.
            if (Now() - g_pressed > kAgainMs) {
                g_pressed = Now();
                Press(c, me, kHosts);
            }
            return Late("the client could not take the host's battery");
        }
        DM::Send(s, DM::Tag::kCharger, kTakeDone);
        Go(St::Charge);
        return;
    case St::Charge:
        if (Slot(c, kMine) < 100.f) return Late("the battery does not charge on the client");
        UE_LOGI("[CHARGER] the client sees the battery full");
        DM::Send(s, DM::Tag::kCharger, kFullSeen);
        Go(St::Done);
        return;
    case St::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kCharger);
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
}

}  // namespace coop::dev::charger_drill
