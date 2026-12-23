// coop/dev/child_prop_drill.cpp -- see coop/dev/child_prop_drill.h.

#include "coop/dev/child_prop_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/child_prop_break.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::child_prop_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace CP = coop::child_prop_break;
using ue_wrap::FVector;

constexpr const char* kVerdict = "child_prop";
constexpr const char* kHead    = "[CHILD-DRILL] ";
constexpr const wchar_t* kDoor = L"prop_bunkhouseDoor_C";
constexpr int kMaxSwings       = 40;       // a crowbar deals 10 a swing
constexpr uint64_t kSwingMs    = 1500;     // the swing's own animation and recovery
constexpr uint64_t kReadMs     = 5000;     // from a break's word, or slot 2's ready edge, to the read
constexpr uint64_t kHandMs     = 3000;     // a crowbar into the hand, and a look, before the swing
constexpr uint64_t kBoundMs    = 280000;   // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::child_prop_drill) == "run";
    return on;
}

// HOST: Arm, Live (slot 1 reads door A), Far (the far swing), Join (slot 2 reads door A), Send, Swing, Both, Done.
// CLIENT: Arm, Live, Far, Send, Swing, Both, Done; slot 2 goes Arm, Join, Both, Done.
enum class Step : uint8_t { Arm, Live, Far, Join, Send, Swing, Both, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;      // CLIENT: when the awaited word came
uint64_t g_swingMs = 0;     // CLIENT: the next swing
int g_swings = 0;
bool g_ok = true;           // HOST: every leg so far held
bool g_got1 = false, g_got2 = false;   // HOST, Both: each client's reading taken
uint32_t g_refused0 = 0;    // HOST: the refusals before the far swing
std::string g_said;         // HOST: the legs' readings
std::string g_a, g_b;       // the two doors' names, the same on every peer

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_fromMs = 0; }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

std::string NameOf(void* o) {
    const std::wstring w = R::ToString(R::NameOf(o));
    return std::string(w.begin(), w.end());
}

// The hung doors in this world, by name; the class's template stands at the origin.
std::vector<std::string> Doors() {
    std::vector<std::string> out;
    for (void* o : R::FindObjectsByClass(kDoor)) {
        FVector p{};
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__") && E::TryGetActorLocation(o, p) &&
            std::fabs(p.X) + std::fabs(p.Y) > 1000.f)
            out.push_back(NameOf(o));
    }
    std::sort(out.begin(), out.end());
    return out;
}
void* Door(const std::string& name) {
    for (void* o : R::FindObjectsByClass(kDoor))
        if (o && R::IsLive(o) && NameOf(o) == name) return o;
    return nullptr;
}

// The loose doors in this world: what a break makes, a plain prop_C of the row bh_door.
int Loose() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_C"))
        if (o && R::IsLive(o) && R::ClassNameOf(o) == L"prop_C" && ue_wrap::prop::GetPropNameString(o) == L"bh_door") ++n;
    return n;
}
std::string Reading(const std::string& door) {
    return std::to_string(Door(door) ? 1 : 0) + " " + std::to_string(Loose());
}

bool Centre(void* door, FVector& at) {
    FVector ext{};
    return E::GetActorBounds(door, false, at, ext);
}

// A standing place 130 cm off the door whose line to the door's middle the swing's own channel finds clear.
bool PlaceBy(void* door, FVector& feet) {
    static const uint8_t kStatic[] = {0};
    FVector mid{};
    void* const body = coop::players::Registry::Get().Local();
    if (!body || !Centre(door, mid)) return false;
    for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * 0.3926991f;
        const FVector eye{mid.X + 130.f * std::cos(a), mid.Y + 130.f * std::sin(a), mid.Z + 30.f};
        ue_wrap::trace::Hit hit{}, floor{};
        if (!ue_wrap::trace::LineHitChannel(body, eye, mid, 0, nullptr, 0, &hit) || !hit.blocked || hit.actor != door) continue;
        if (!ue_wrap::trace::LineHitForObjects(body, eye, FVector{eye.X, eye.Y, eye.Z - 300.f}, kStatic, 1, nullptr, 0, &floor) ||
            !floor.blocked)
            continue;
        feet = floor.point;
        return true;
    }
    return false;
}

// HOST: `line`'s reading "<door stands> <loose doors>" of the player `leg`.
bool Judge(const char* line, const char* leg, int loose) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    int stands = -1, n = -1;
    if (std::sscanf(rest.c_str(), "%d %d", &stands, &n) != 2) {
        HostEnds(RV::Outcome::Invalid, g_said + leg + " said '" + rest + "'");
        return false;
    }
    const bool ok = stands == 0 && n == loose;
    g_ok = g_ok && ok;
    g_said += std::string(leg) + (stands ? " stands" : " gone") + " loose " + std::to_string(n) + "/" + std::to_string(loose) +
              (ok ? "; " : " WRONG; ");
    return true;
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the first break");
        const std::vector<std::string> doors = Doors();
        if (doors.size() < 2) return HostEnds(RV::Outcome::Invalid, "fewer than two bunkhouse doors in this world");
        g_a = doors[0];
        g_b = doors[1];
        void* const a = Door(g_a);
        const int before = Loose();
        // A lethal hit's own entry: addDamage hands it to the door's physics impact, which runs `broken` and destroys it.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"addDamage"));
        if (!f.valid() || !f.Set<float>(L"damage", 100000.f) || !ue_wrap::Call(a, f) || Door(g_a))
            return HostEnds(RV::Outcome::Invalid, "the host could not break " + g_a);
        UE_LOGI("%shost: broke %s, loose doors %d -> %d", kHead, g_a.c_str(), before, Loose());
        if (Loose() != before + 1) return HostEnds(RV::Outcome::Invalid, "the host's break made no loose door");
        DC::Say(W("host broke ") + g_a + " " + g_b);
        Next(Step::Live);
        return;
    }
    case Step::Live:
        if (!Judge("c1 live=", "A slot 1", Loose())) return;
        g_refused0 = CP::DevRefused();
        DC::Say(W("host far"));
        Next(Step::Far);
        return;
    case Step::Far: {
        std::string rest;
        if (!DC::SeenRestOf(W("c1 far="), &rest)) return;
        if (InStep() < kReadMs) return;   // the ask rides ahead of its word, and is served a tick later
        const bool refused = CP::DevRefused() > g_refused0 && CP::DevApplied() == 0;
        const bool ok = rest == "1" && refused && Door(g_b);
        g_ok = g_ok && ok;
        g_said += std::string("far swing ") + (rest != "1" ? "not asked WRONG; " : ok ? "refused; " : "taken WRONG; ");
        Next(Step::Join);
        return;
    }
    case Step::Join: {
        if (!Judge("c2 join=", "A slot 2", Loose())) return;
        void* const b = Door(g_b);
        FVector feet{};
        if (!b || !PlaceBy(b, feet)) return HostEnds(RV::Outcome::Invalid, g_said + "no place to swing at " + g_b + " from");
        feet.Z += 95.f;
        if (!coop::teleport_client::OrderToPose(*s, 1, feet, ue_wrap::FRotator{}))
            return HostEnds(RV::Outcome::Invalid, g_said + "slot 1 could not be sent to " + g_b);
        Next(Step::Send);
        return;
    }
    case Step::Send: {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        void* const b = Door(g_b);
        FVector at{}, mid{};
        if (!b || !Centre(b, mid)) return HostEnds(RV::Outcome::Invalid, g_said + g_b + " went before the swing");
        if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), at) ||
            std::hypot(at.X - mid.X, at.Y - mid.Y) > 250.f)
            return;
        DC::Say(W("host swing"));
        Next(Step::Swing);
        return;
    }
    case Step::Swing: {
        std::string rest;
        if (!DC::SeenRestOf(W("c1 swung="), &rest)) return;
        const bool gone = !Door(g_b);
        g_ok = g_ok && gone;
        g_said += "B host " + std::string(gone ? "gone" : "stands WRONG") + " after " + rest + " swings (" +
                  std::to_string(CP::DevApplied()) + " landed); ";
        DC::Say(W("host read"));
        Next(Step::Both);
        return;
    }
    case Step::Both:
        if (!g_got1) g_got1 = Judge("c1 b=", "B slot 1", Loose());
        if (g_step == Step::Both && !g_got2) g_got2 = Judge("c2 b=", "B slot 2", Loose());
        if (g_step == Step::Both && g_got1 && g_got2) HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    default:
        return;
    }
}

// True once `word` was seen `ms` ago.
bool Since(const char* word, uint64_t ms) {
    if (!g_fromMs && DC::SeenHas(W(word))) g_fromMs = ::GetTickCount64();
    return g_fromMs && ::GetTickCount64() - g_fromMs >= ms;
}

// The doors' names off the host's word.
bool TakeNames() {
    std::string rest;
    if (!DC::SeenRestOf(W("host broke "), &rest)) return false;
    const size_t sp = rest.find(' ');
    if (sp == std::string::npos) return false;
    g_a = rest.substr(0, sp);
    g_b = rest.substr(sp + 1);
    return true;
}

void Swing(void* body) {
    void* const door = Door(g_b);
    void* const pc = E::GetController(body);
    FVector eye{}, mid{};
    if (door && pc && E::TryGetActorLocation(body, eye) && Centre(door, mid)) {
        eye.Z += 60.f;
        const float dx = mid.X - eye.X, dy = mid.Y - eye.Y, dz = mid.Z - eye.Z;
        E::SetControlRotation(pc, ue_wrap::FRotator{std::atan2(dz, std::hypot(dx, dy)) * 57.29578f,
                                                    std::atan2(dy, dx) * 57.29578f, 0.f});
    }
    if (InStep() < kHandMs || ::GetTickCount64() < g_swingMs) return;
    if (!door || g_swings >= kMaxSwings) {
        DC::Say(W("c1 swung=") + std::to_string(g_swings));
        Next(Step::Both);
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(body), L"attack"));
    const bool ran = f.valid() && ue_wrap::Call(body, f);
    ++g_swings;
    g_swingMs = ::GetTickCount64() + kSwingMs;
    UE_LOGI("%sclient: swing %d (ran=%d)", kHead, g_swings, ran ? 1 : 0);
}

void ClientTick(uint8_t me) {
    void* const body = coop::players::Registry::Get().Local();
    if (!body) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) {
            coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
            DC::Say(W("c1 ready"));
        }
        Next(me == 1 ? Step::Live : me == 2 ? Step::Join : Step::Done);
        return;
    case Step::Live:
        if (!Since("host broke ", kReadMs) || !TakeNames()) return;
        DC::Say(W("c1 live=") + Reading(g_a));
        Next(Step::Far);
        return;
    case Step::Far: {
        if (!Since("host far", 0)) return;
        void* const b = Door(g_b);
        FVector mid{};
        const bool asked = b && Centre(b, mid) && CP::AskHit(b, 100000.f, mid);
        DC::Say(W("c1 far=") + (asked ? "1" : "0"));
        Next(Step::Send);
        return;
    }
    case Step::Join: {
        if (InStep() < 2 * kReadMs) return;
        // The host's word was said before this join: the broken door is the one of the host's list this world lacks or keeps.
        const std::vector<std::string> doors = Doors();
        DC::Say(W("c2 join=") + (doors.size() == 4 ? "1 " : doors.size() == 3 ? "0 " : "? ") + std::to_string(Loose()));
        Next(Step::Both);
        return;
    }
    case Step::Send:
        if (!Since("host swing", 0)) return;
        Next(Step::Swing);
        return;
    case Step::Swing:
        Swing(body);
        return;
    case Step::Both: {
        if (!Since("host read", kReadMs)) return;
        const size_t left = Doors().size();
        DC::Say(W(me == 1 ? "c1 b=" : "c2 b=") + (left == 2 ? "0 " : "1 ") + std::to_string(Loose()));
        Next(Step::Done);
        return;
    }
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
    g_stepMs = 0;
    g_swingMs = 0;
    g_swings = 0;
    g_ok = true;
    g_got1 = g_got2 = false;
    g_said.clear();
    g_a.clear();
    g_b.clear();
}

}  // namespace coop::dev::child_prop_drill
