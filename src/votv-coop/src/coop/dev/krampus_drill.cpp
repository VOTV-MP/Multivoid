// coop/dev/krampus_drill.cpp -- see coop/dev/krampus_drill.h.

#include "coop/dev/krampus_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // StartBackgroundWalk: slot 1 onto its copy
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

namespace coop::dev::krampus_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SG = ue_wrap::script_gate;

constexpr const char* kVerdict = "krampus";
constexpr const char* kHead    = "[KRAMPUS-DRILL] ";
constexpr const wchar_t* kKrampus = L"npc_krampus_C";
constexpr uint64_t kFireGapMs  = 6000;     // between the host's throws: each fireball's flight
constexpr uint32_t kSettle     = 240;      // ticks: a copy's stab read, then the read after the walk or the last throw
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

enum class Arm : uint8_t { Off, Copy, Fire };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::krampus_drill);
        return v == "copy" ? Arm::Copy : v == "fire" ? Arm::Fire : Arm::Off;
    }();
    return a;
}

enum class Step : uint8_t { Arm, Hold, Await, Walk, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0, g_throwMs = 0;
uint32_t g_ticks = 0;
int g_throws = 0, g_peak = 0;
ue_wrap::FVector g_holdAt{};
ue_wrap::CachedObjRef g_krampus;   // HOST
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

// CLIENT: punches on the local player that no host delivery made: its own copy's.
UE_FACT_FN(kRowPunch, "krampus_drill", L"mainPlayer_C", L"punch", Declared);
constexpr int kTagPunch = 0x4B524D50;   // 'KRMP'
uint32_t g_own = 0;
SG::Verdict OnPunchPre(const SG::Call& c) {
    if (c.object && coop::players::Registry::Get().IsLocal(c.object) && !coop::player_hit::InApply()) ++g_own;
    return SG::Verdict::Run;
}

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void* Find() {
    for (void* o : R::FindObjectsByClass(kKrampus))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return o;
    return nullptr;
}
int LiveFireballs() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"fireball_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}
constexpr const wchar_t* kStabEntry =
    L"BndEvt__krampus_stabRadius_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
bool RunNoArgs(void* obj, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    return f.valid() && ue_wrap::Call(obj, f);
}

void EndKrampus() {
    if (void* k = g_krampus.Get()) E::DestroyActor(k);
    g_krampus.Reset();
}
void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    EndKrampus();
    Next(Step::Done);
}
void Stamp(void* /*ctx*/, void* actor) { ue_wrap::spawner_stamp::Stamp(R::ClassOf(actor), actor); }

void HostTick(coop::net::Session* s, Arm arm) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector c{}, h{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), c) ||
            !E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the client's puppet never had a pose");
            return;
        }
        float dx = c.X - h.X, dy = c.Y - h.Y;   // beyond slot 1, away from the host: the host's own stab reaches no one
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d < 50.f) { dx = 1.f; dy = 0.f; } else { dx /= d; dy /= d; }
        const float out = arm == Arm::Copy ? 800.f : 1200.f;
        g_holdAt = ue_wrap::FVector{c.X + dx * out, c.Y + dy * out, c.Z + 20.f};
        void* const k = ue_wrap::item_spawn::Spawn(kKrampus, g_holdAt, &Stamp);
        if (!k) return HostEnds(RV::Outcome::Invalid, "the Krampus did not spawn");
        g_krampus.Set(k);
        UE_LOGI("%shost: a Krampus %.0f m past slot 1 (element %u)", kHead, out / 100.f,
                coop::world_actor_sync::HostEnrollExSpawn(k));
        g_throws = 0;
        g_throwMs = ::GetTickCount64();
        DC::Say(W("host made"));
        Next(Step::Hold);
        return;
    }
    case Step::Hold: {
        void* const k = g_krampus.Get();
        if (!k) return HostEnds(RV::Outcome::Invalid, "the Krampus went before the drill ended");
        ue_wrap::puppet::DisableCharacterTicks(k);   // held where it was made: no chase, so it reaches no one
        E::SetActorLocation(k, g_holdAt);
        if (arm == Arm::Fire && g_throws < 3 && ::GetTickCount64() - g_throwMs >= kFireGapMs) {
            ++g_throws;
            g_throwMs = ::GetTickCount64();
            UE_LOGI("%shost: the Krampus's throw %d (ran %d), fireballs here %d", kHead, g_throws,
                    RunNoArgs(k, L"fireball") ? 1 : 0, LiveFireballs());
            if (g_throws == 3) DC::Say(W("host thrown"));
        }
        std::string rest;
        if (DC::SeenRestOf(W("c1 own="), &rest)) {
            const unsigned long own = std::strtoul(rest.c_str(), nullptr, 10);
            return HostEnds(own == 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "slot 1 stood on its copy of the host's Krampus: its copy punched it " + std::to_string(own) + " times");
        }
        if (DC::SeenRestOf(W("c1 fireballs="), &rest)) {
            const unsigned long n = std::strtoul(rest.c_str(), nullptr, 10);
            return HostEnds(n > 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "the host's Krampus threw three: slot 1 held up to " + std::to_string(n) + " at once");
        }
        if (DC::SeenRestOf(W("c1 invalid "), &rest)) return HostEnds(RV::Outcome::Invalid, "client: " + rest);
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    }
    default:
        return;
    }
}

void ClientSays(const std::string& what) {
    UE_LOGI("%sclient: %s", kHead, what.c_str());
    DC::Say(W("c1 ") + what);
    g_step = Step::Done;
}

void ClientTick(uint8_t me, Arm arm) {
    if (me != 1) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (arm == Arm::Copy && !SG::WatchName(kRowPunch, kTagPunch, &OnPunchPre, nullptr)) return ClientSays("invalid the punch watch was refused");
        DC::Say(W("c1 ready"));
        Next(Step::Await);
        return;
    case Step::Await: {
        if (Expired()) return ClientSays("invalid no copy of the host's Krampus came");
        if (arm == Arm::Fire) {
            if (!DC::SeenHas(W("host made"))) return;
            const int n = LiveFireballs();
            if (n > g_peak) g_peak = n;
            if (!DC::SeenHas(W("host thrown")) || ++g_ticks < kSettle) return;
            return ClientSays("fireballs=" + std::to_string(g_peak));
        }
        void* const k = Find();
        if (!k || ++g_ticks < kSettle) return;
        // The copy's own stab read: in its graph, playeroverlap takes this machine's player as the stab's target.
        const int32_t modeOff = R::FindPropertyOffset(R::ClassOf(k), L"mode");
        if (modeOff >= 0) static_cast<uint8_t*>(k)[modeOff] = 0;
        const bool ran = RunNoArgs(k, L"playeroverlap");
        ue_wrap::FVector at{};
        E::TryGetActorLocation(k, at);
        g_walk = coop::director::StartBackgroundWalk(at, 90.f, 60);
        UE_LOGI("%sclient: its copy's playeroverlap ran %d; walking onto it", kHead, ran ? 1 : 0);
        Next(Step::Walk);
        return;
    }
    case Step::Walk: {
        if (!g_walk || g_walk->state.load() == 0) return;
        if (g_ticks == 0) {
            // Its stab: the stab radius's overlap entry punches stabplayer. A copy's inert body raises no overlap, so the
            // entry is run as the overlap would run it, with stabplayer set to this machine's player as playeroverlap sets
            // it; only the parked graph stands between that entry and a punch.
            if (void* const k = Find()) {
                const int32_t stabOff = R::FindPropertyOffset(R::ClassOf(k), L"stabPlayer");
                void* const me = coop::players::Registry::Get().Local();
                if (stabOff >= 0 && me) *reinterpret_cast<void**>(static_cast<uint8_t*>(k) + stabOff) = me;
                const bool ran = RunNoArgs(k, kStabEntry);
                UE_LOGI("%sclient: its copy's stab entry called %d (stabPlayer %s)", kHead, ran ? 1 : 0, stabOff >= 0 && me ? "set" : "unset");
            }
        }
        if (++g_ticks < kSettle) return;
        return ClientSays("own=" + std::to_string(g_own) + " (walk state " + std::to_string(g_walk->state.load()) + ")");
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s, arm);
    else ClientTick(coop::players::Registry::Get().LocalPeerId(), arm);
}

void OnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    EndKrampus();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
    g_peak = 0;
}

}  // namespace coop::dev::krampus_drill
