// coop/dev/funguy_drill.cpp -- see coop/dev/funguy_drill.h.

#include "coop/dev/funguy_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/funguy_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/funguy.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::funguy_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace FG = ue_wrap::funguy;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "funguy";
constexpr const char* kHead    = "[FUNGUY-DRILL] ";
constexpr uint64_t kReadMs  = 4000;     // from a word, or slot 2's ready edge, to the reading it asks for
constexpr uint64_t kSpeakMs = 9000;     // from the wake to its reading: the jump montage, then its voices
constexpr uint64_t kSendMs  = 3000;     // between slot 1's trips onto the running Duende
constexpr int      kMaxSends = 15;
constexpr uint64_t kBoundMs = 200000;   // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::funguy_drill) == "run";
    return on;
}

// HOST: Arm, Fall (both land), Landed (slot 1's reading), Woken (slot 1's reading), Join (slot 2's), Punch, Done.
// CLIENT: Arm, Landed, Woken, Punch, Done; slot 2 goes Arm, Join, Done.
enum class Step : uint8_t { Arm, Fall, Landed, Woken, Join, Punch, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;      // CLIENT: when the awaited word came
uint64_t g_sendMs = 0;      // HOST: slot 1's next trip
int g_sends = 0;
bool g_ok = true;           // HOST: every leg so far held
uint32_t g_hits0 = 0;       // the hits delivered (host) or applied (client) before the punch
uint32_t g_voices0 = 0;     // CLIENT: the voices shown before the wake
uint32_t g_a = EL::kInvalidId, g_b = EL::kInvalidId;   // the two Duendes' element ids: A is woken, B stays in the ground
std::string g_said;         // HOST: the legs' readings
void* g_spawned[2] = {};    // HOST, Fall: the two, until their elements are read

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_fromMs = 0; }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void* Duende(uint32_t eid) {
    void* const a = EL::LiveActorOfType(eid, EL::ElementType::Npc);
    return FG::Is(a) ? a : nullptr;
}

bool Hidden(void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(actor), L"bHidden", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(actor)[off] & mask) != 0;
}

// "<shown><in the ground>" of one Duende, or "--" when it is not here.
std::string Look(uint32_t eid) {
    void* const d = Duende(eid);
    if (!d) return "--";
    return std::string(Hidden(d) ? "0" : "1") + (FG::InGround(d) ? "1" : "0");
}
std::string Looks() { return Look(g_a) + " " + Look(g_b); }

bool RunOn(void* obj, const wchar_t* fn) {
    ue_wrap::ParamFrame f(obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr);
    return f.valid() && ue_wrap::Call(obj, f);
}

// A place `kDropCm` over the highest static floor, 25 m off the host at angle `i` of 16. So high the wake radius, on from
// BeginPlay, holds nothing yet.
constexpr float kOffCm = 2500.f, kDropCm = 3000.f;
bool PlaceAt(void* body, int i, FVector& at) {
    static const uint8_t kStatic[] = {0};
    FVector me{};
    if (!E::TryGetActorLocation(body, me)) return false;
    const float a = static_cast<float>(i) * 0.3926991f;
    const FVector top{me.X + kOffCm * std::cos(a), me.Y + kOffCm * std::sin(a), me.Z + 6000.f};
    ue_wrap::trace::Hit floor{};
    ue_wrap::trace::LineHitForObjects(body, top, FVector{top.X, top.Y, me.Z - 3000.f}, kStatic, 1, nullptr, 0, &floor);
    if (!floor.blocked) return false;
    at = FVector{floor.point.X, floor.point.Y, floor.point.Z + kDropCm};
    return true;
}

// The wake radius off, as `awake` leaves it: only this drill (or the 30 s roll) wakes the two.
bool CloseWakeRadius(void* funguy) {
    static R::InstanceOffset s_radius(L"awakeRadius");
    const int32_t off = s_radius.Of(funguy);
    void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(funguy) + off) : nullptr;
    return c && R::IsLive(c) && E::SetComponentCollisionEnabled(c, 0);
}

// As the gamemode's ticker mints one: the class's begin-deferred spawn, stamped, then finished.
void* Mint(const FVector& at) {
    namespace CR = ue_wrap::class_resolve;
    const CR::Resolved r = CR::ResolveClass(ue_wrap::profile::name::NpcClass_Funguy, CR::AnyFamily(), CR::Load::Immediate);
    void* const a = r.state == CR::ClassState::Found && r.cls ? E::BeginDeferredSpawn(r.cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(r.cls, a);
    return E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

void Leg(const std::string& name, bool ok, const std::string& got) {
    g_ok = g_ok && ok;
    g_said += name + " " + got + (ok ? "; " : " WRONG; ");
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    std::string rest;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the first Duende");
        void* const body = coop::players::Registry::Get().Local();
        int n = 0;
        for (int i = 0; body && i < 16 && n < 2; ++i) {
            FVector at{};
            if (!PlaceAt(body, i, at)) continue;
            g_spawned[n] = Mint(at);
            if (!g_spawned[n]) return HostEnds(RV::Outcome::Invalid, "a Duende could not be minted");
            if (!CloseWakeRadius(g_spawned[n])) return HostEnds(RV::Outcome::Invalid, "a wake radius could not be closed");
            ++n;
            i += 3;   // the second a quarter turn on
        }
        if (n < 2) return HostEnds(RV::Outcome::Invalid, "no two floors 25 m off the host");
        Next(Step::Fall);
        return;
    }
    case Step::Fall: {
        for (void* d : g_spawned)
            if (!R::IsLive(d) || !FG::Is(d)) return HostEnds(RV::Outcome::Invalid, "a Duende went before it landed");
        if (!FG::Landed(g_spawned[0]) || !FG::Landed(g_spawned[1])) return;
        g_a = EL::Registry::Get().EidForActor(g_spawned[0]);
        g_b = EL::Registry::Get().EidForActor(g_spawned[1]);
        if (!Duende(g_a) || !Duende(g_b)) return HostEnds(RV::Outcome::Invalid, "a landed Duende has no element");
        if (Looks() != "11 11") return HostEnds(RV::Outcome::Invalid, "the host's own two stand as " + Looks() + " once landed");
        DC::Say(W("host landed ") + std::to_string(g_a) + " " + std::to_string(g_b));
        Next(Step::Landed);
        return;
    }
    case Step::Landed:
        if (!DC::SeenRestOf(W("c1 landed="), &rest)) return;
        if (Looks() != "11 11") return HostEnds(RV::Outcome::Invalid, g_said + "one woke by itself: " + Looks());
        Leg("landed, slot 1", rest == "11 11", rest);
        if (!RunOn(Duende(g_a), L"awake")) return HostEnds(RV::Outcome::Invalid, g_said + "the host's awake did not run");
        DC::Say(W("host woke"));
        Next(Step::Woken);
        return;
    case Step::Woken: {
        if (!DC::SeenRestOf(W("c1 woke="), &rest)) return;
        if (Looks() != "10 11") return HostEnds(RV::Outcome::Invalid, g_said + "the host's stand as " + Looks() + " after the wake");
        const size_t sp = rest.rfind(' ');
        const std::string looks = sp == std::string::npos ? rest : rest.substr(0, sp);
        const int voices = sp == std::string::npos ? 0 : std::atoi(rest.c_str() + sp + 1);
        Leg("woken, slot 1", looks == "10 11" && voices > 0, looks + " voices " + std::to_string(voices));
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 joined before the wake was read");
        Next(Step::Join);
        return;
    }
    case Step::Join:
        if (!DC::SeenRestOf(W("c2 join="), &rest)) return;
        if (Looks() != "10 11") return HostEnds(RV::Outcome::Invalid, g_said + "the host's stand as " + Looks() + " at the join");
        Leg("join, slot 2", rest == "10 11", rest);
        g_hits0 = coop::player_damage::DeliveredCount();
        DC::Say(W("host punch"));
        g_sendMs = ::GetTickCount64() + kSendMs;   // slot 1 reads its count at the word, before the first trip
        Next(Step::Punch);
        return;
    case Step::Punch: {
        if (DC::SeenRestOf(W("c1 hit="), &rest)) {
            const uint32_t sent = coop::player_damage::DeliveredCount() - g_hits0;
            Leg("punch, slot 1", sent > 0 && rest == "1", "delivered " + std::to_string(sent) + " applied " + rest);
            return HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        }
        if (::GetTickCount64() < g_sendMs) return;
        g_sendMs = ::GetTickCount64() + kSendMs;
        void* const a = Duende(g_a);
        FVector at{};
        if (!a || !E::TryGetActorLocation(a, at)) return HostEnds(RV::Outcome::Invalid, g_said + "the Duende left before the punch");
        if (++g_sends > kMaxSends) {
            Leg("punch, slot 1", false, "none in " + std::to_string(kMaxSends) + " trips");
            return HostEnds(RV::Outcome::Fail, g_said);
        }
        if (!coop::teleport_client::OrderToPose(*s, 1, FVector{at.X, at.Y, at.Z + 40.f}, ue_wrap::FRotator{}))
            return HostEnds(RV::Outcome::Invalid, g_said + "slot 1 could not be sent onto the Duende");
        return;
    }
    default:
        return;
    }
}

// True once `word` was seen `ms` ago.
bool Since(const char* word, uint64_t ms) {
    if (!g_fromMs && DC::SeenHas(W(word))) g_fromMs = ::GetTickCount64();
    return g_fromMs && ::GetTickCount64() - g_fromMs >= ms;
}

bool TakeIds() {
    std::string rest;
    return DC::SeenRestOf(W("host landed "), &rest) && std::sscanf(rest.c_str(), "%u %u", &g_a, &g_b) == 2;
}

// Slot 2 joins after the host's word, so it finds the two itself: the host said A's id first and minted it first, and a
// fresh id is above the last one's.
void FindTwo() {
    std::vector<EL::Registry::ActorIdPair> npcs;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Npc, npcs);
    g_a = g_b = EL::kInvalidId;
    for (const auto& n : npcs) {
        if (!Duende(n.id)) continue;
        if (g_a == EL::kInvalidId) g_a = n.id;
        else g_b = n.id;
    }
    if (g_b != EL::kInvalidId && g_b < g_a) std::swap(g_a, g_b);
}

void ClientTick(uint8_t me) {
    if (!coop::players::Registry::Get().Local()) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Landed : me == 2 ? Step::Join : Step::Done);
        return;
    case Step::Landed:
        if (!Since("host landed ", kReadMs) || !TakeIds()) return;
        DC::Say(W("c1 landed=") + Looks());
        // This copy's own wake: refused, it stays in the ground, and the woken reading says so.
        UE_LOGI("%sclient: awake run on this copy of the second (ran=%d)", kHead, RunOn(Duende(g_b), L"awake") ? 1 : 0);
        g_voices0 = coop::funguy_sync::DevVoicesShown();
        Next(Step::Woken);
        return;
    case Step::Woken:
        if (!Since("host woke", kSpeakMs)) return;
        DC::Say(W("c1 woke=") + Looks() + " " + std::to_string(coop::funguy_sync::DevVoicesShown() - g_voices0));
        Next(Step::Punch);
        return;
    case Step::Join:
        if (InStep() < 2 * kReadMs) return;
        FindTwo();
        DC::Say(W("c2 join=") + Looks());
        Next(Step::Done);
        return;
    case Step::Punch:
        if (!g_fromMs) {
            if (!Since("host punch", 0)) return;
            g_hits0 = coop::player_hit::AppliedCount();
        }
        if (coop::player_hit::AppliedCount() == g_hits0) return;
        DC::Say(W("c1 hit=1"));
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    Next(Step::Arm);
    g_stepMs = g_sendMs = 0;
    g_sends = 0;
    g_ok = true;
    g_hits0 = g_voices0 = 0;
    g_a = g_b = EL::kInvalidId;
    g_said.clear();
    g_spawned[0] = g_spawned[1] = nullptr;
}

}  // namespace coop::dev::funguy_drill
