// coop/dev/furfur_drill_host.cpp -- the host's fixtures and every verdict of the Furfur drill: each arm in turn, its start told
// to the clients; the Furfur it spawns by slot 1 and the player it haunts, or the skull slot 1 dropped, laid at the host's feet
// and lit. See coop/dev/furfur_drill.h.

#include "furfur_drill_detail.h"

#include "coop/creatures/furfur_haunt.h"
#include "coop/creatures/furfur_sight.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drop_intent.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cwchar>
#include <string>

namespace coop::dev::furfur_drill::detail {

namespace {

namespace CR = ue_wrap::class_resolve;
namespace DM = coop::dev::drill_marker;
namespace E = ue_wrap::engine;
namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;

enum class HSt { Start, WaitSlot1, Judge, WaitSkull, Burning };
HSt g_h = HSt::Start;
int g_armIndex = 0;
uint64_t g_stepAt = 0;
void* g_furfur = nullptr;
ue_wrap::CachedObjRef g_furfurRef;   // g_furfur, checked each tick
void* g_skull = nullptr;   // the skull slot 1's release put down
bool g_subscribed = false;
// The lanes' counts at the arm's start: each arm judges what moved in it.
uint32_t g_vanished0 = 0, g_refused0 = 0, g_met0 = 0, g_onSlot10 = 0;

Arm Current() {
    int n = 0;
    const Arm* const arms = Arms(n);
    return g_armIndex < n ? arms[g_armIndex] : Arm::Off;
}

void Go(HSt s) {
    g_h = s;
    g_stepAt = Now();
}

// The arm is judged: the next one starts, or the run ends.
void Next() {
    ++g_armIndex;
    g_furfur = nullptr;
    coop::furfur_sight::DevHoldOwnSight(false);
    Go(HSt::Start);
}

bool Late(Arm arm, const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    Invalid(arm, "%s", why);
    Next();
    return true;
}

void* Slot1Body() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

bool RunOn(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(o ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    return f.valid() && ue_wrap::Call(o, f);
}

void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring& cls, void* actor) {
    if (slot == 1 && actor && _wcsicmp(cls.c_str(), L"prop_wendSkull_C") == 0) g_skull = actor;
}

// The Furfur 6 m from slot 1, haunting `slot`, shown by its own `appear`. In the seen and forged arms the host's own sight
// test is held, so only a sighting the lane takes vanishes it.
void SpawnFixture(coop::net::Session& s, Arm arm, void* body) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(body, at);
    const ue_wrap::FVector to{at.X + kFixtureCm, at.Y, at.Z + 50.f};
    const CR::Resolved r = CR::ResolveClass(L"wendussy_C", CR::AnyFamily(), CR::Load::Immediate);
    void* const a = r.state == CR::ClassState::Found && r.cls ? E::BeginDeferredSpawn(r.cls, to, ue_wrap::FRotator{}) : nullptr;
    g_furfur = a && E::FinishDeferredSpawn(a, to, ue_wrap::FRotator{}) ? a : nullptr;
    if (!g_furfur) {
        Invalid(arm, "the Furfur did not spawn by slot 1");
        Next();
        return;
    }
    g_furfurRef.Set(g_furfur);
    const uint8_t haunts = arm == Arm::Forged ? 0 : 1;
    if (arm == Arm::Seen || arm == Arm::Forged) coop::furfur_sight::DevHoldOwnSight(true);
    coop::furfur_haunt::DevHaunt(g_furfur, haunts);
    const bool ran = RunOn(g_furfur, L"appear");
    const uint32_t eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(g_furfur));
    Fact("%s: a Furfur eid=%u at %.0f %.0f %.0f haunting slot %u; its appear ran %d, shown %d, drawn here %d", ArmName(arm),
         eid, to.X, to.Y, to.Z, haunts, ran ? 1 : 0, F::IsHidden(g_furfur) ? 0 : 1, F::IsDrawnHere(g_furfur) ? 1 : 0);
    if (arm == Arm::Haunt && F::IsDrawnHere(g_furfur)) {
        Fail(arm, "the host draws the Furfur that haunts slot 1 (its appear showed it here)");
        Next();
        return;
    }
    if (arm == Arm::Forged) DM::SendToSlot(s, 1, DM::Tag::kFurfur, eid | kEidBit);
    Go(HSt::Judge);
}

void Judge(Arm arm) {
    const auto& sight = coop::furfur_sight::DevRead();
    const uint32_t vanished = sight.vanished[1] - g_vanished0, refused = sight.refused[1] - g_refused0;
    switch (arm) {
    case Arm::Seen:
        if (vanished > 0) {
            Pass(arm, "slot 1's sighting vanished the host's Furfur (its disappear ran on the host)");
            return Next();
        }
        if (PeerSaid(ArmWord(kNotAsked, arm))) {
            Fail(arm, "slot 1's copy met its disappear and asked the host nothing");
            return Next();
        }
        break;
    case Arm::Haunt:
        if (PeerSaid(ArmWord(kShown, arm))) {
            Pass(arm, "slot 1's copy shows at the host's word, and the host does not draw its own");
            return Next();
        }
        break;
    case Arm::Forged:
        if (vanished > 0) {
            Fail(arm, "slot 1's forged sighting vanished a Furfur that haunts the host");
            return Next();
        }
        if (refused > 0 && PeerSaid(ArmWord(kForged, arm)) && !F::IsHidden(g_furfur)) {
            Pass(arm, "slot 1's forged sighting was refused and the host's Furfur still shows");
            return Next();
        }
        break;
    case Arm::Join:
        if (PeerSaid(ArmWord(kJoinRan, arm))) {
            Fail(arm, "slot 2's copy ran its own move or appear: it places itself by slot 2's camera");
            return Next();
        }
        if (PeerSaid(ArmWord(kJoinRefused, arm))) {
            Pass(arm, "slot 2 joined while slot 1's Furfur shows, its copy's own move was refused and so was its map's own Furfur's");
            return Next();
        }
        break;
    default:
        break;
    }
    Late(arm, "no verdict's event came");
}

}  // namespace

void HostTick(coop::net::Session& s) {
    const Arm arm = Current();
    if (arm == Arm::Off) return EndAll();
    if (g_furfur && !g_furfurRef.Alive()) g_furfur = nullptr;
    switch (g_h) {
    case HSt::Start: {
        const auto& sight = coop::furfur_sight::DevRead();
        const auto& haunt = coop::furfur_haunt::DevRead();
        g_vanished0 = sight.vanished[1];
        g_refused0 = sight.refused[1];
        g_met0 = haunt.skullMet;
        g_onSlot10 = haunt.skullOnSlot1;
        Fact("arm %s starts", ArmName(arm));
        Go(HSt::WaitSlot1);
        return;
    }
    case HSt::WaitSlot1: {
        // The bound runs from slot 1's world-ready: a join takes as long as it takes.
        if (!s.IsSlotWorldReady(1)) {
            g_stepAt = Now();
            return;
        }
        void* const body = Slot1Body();
        if (!body) {
            Late(arm, "slot 1 is world-ready but its body took no pose");
            return;
        }
        // Told once slot 1 is here: a word sent before its join reaches no one.
        DM::Send(s, DM::Tag::kFurfur, kArmBit | static_cast<uint32_t>(arm));
        if (arm == Arm::Skull) {
            if (!g_subscribed) g_subscribed = coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
            g_skull = nullptr;
            Fact("skull: slot 1 stands here: waiting for its release of a wend skull");
            Go(HSt::WaitSkull);
            return;
        }
        SpawnFixture(s, arm, body);
        return;
    }
    case HSt::Judge:
        // The join arm's bound runs from slot 2's world-ready: it joins once slot 1's join window closes.
        if (arm == Arm::Join && !s.IsSlotWorldReady(2)) g_stepAt = Now();
        if (!g_furfur && arm != Arm::Join) {
            Invalid(arm, "the Furfur ended before a verdict");
            Next();
            return;
        }
        Judge(arm);
        return;
    case HSt::WaitSkull: {
        if (!g_skull || !R::IsLive(g_skull)) {
            Late(arm, "slot 1's skull was never born on the host");
            return;
        }
        // At the host's feet, so the host is the player nearest it: only the release names slot 1.
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        E::TryGetActorLocation(me, at);
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        E::SetActorLocation(g_skull, ue_wrap::FVector{at.X + fwd.X * 100.f, at.Y + fwd.Y * 100.f, at.Z});
        ue_wrap::ParamFrame fr(R::FindDispatchFunctionCached(R::ClassOf(g_skull), L"ignite"));
        const bool lit = fr.valid() && fr.Set<float>(L"fuel", 60.f) && ue_wrap::Call(g_skull, fr);
        Fact("skull: slot 1's skull laid 1 m before the host and lit (ran %d)", lit ? 1 : 0);
        if (!lit) {
            Invalid(arm, "the skull's ignite did not run");
            Next();
            return;
        }
        Go(HSt::Burning);
        return;
    }
    case HSt::Burning: {
        const auto& h = coop::furfur_haunt::DevRead();
        const uint32_t met = h.skullMet - g_met0, onSlot1 = h.skullOnSlot1 - g_onSlot10;
        if (met > onSlot1) {
            Fail(arm, "a Furfur of slot 1's skull haunts another player (%u met, %u on slot 1)", met, onSlot1);
            Next();
            return;
        }
        if (met >= static_cast<uint32_t>(kSkullTen)) {
            Pass(arm, "all ten Furfurs of the skull slot 1 put down haunt slot 1, though the host stands nearest");
            Next();
            return;
        }
        Late(arm, "the skull's ten were not all met");
        return;
    }
    }
}

}  // namespace coop::dev::furfur_drill::detail
