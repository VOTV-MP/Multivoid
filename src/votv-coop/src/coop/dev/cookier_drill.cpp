// coop/dev/cookier_drill.cpp -- see coop/dev/cookier_drill.h.

#include "coop/dev/cookier_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/cookier_sync.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::cookier_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "cookier";
constexpr const char* kHead    = "[COOKIER-DRILL] ";
constexpr uint64_t kReadMs  = 5000;     // from a word to a reading's first look, and from that to its end
constexpr uint64_t kTickMs  = 200;
constexpr uint64_t kBoundMs = 240000;   // any wait (slot 2's join and the last point's walk are the longest); past it, INVALID
constexpr float    kMovedCm = 50.f;     // from the first look's place
constexpr float    kNearCm  = 1000.f;   // a client's place against the host's when its words arrive

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::cookier_drill) == "run";
    return on;
}

// HOST: Arm (the walk begins), Live (slot 1's reading), Join (slot 2's), End (the walk put at its last point until it hides),
// Gone (both clients' readings), Done. CLIENT: Arm, Live (slot 1) or Join (slot 2), Gone, Done.
enum class Step : uint8_t { Arm, Live, Join, End, Gone, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;           // CLIENT: when the awaited word came
bool g_looked = false;           // CLIENT: the reading's first look is taken
FVector g_place{}, g_stepped{};  // CLIENT: that look's place, and its last step's
float g_moved = 0.f, g_steps = 0.f;  // CLIENT: the furthest each has been from there since
bool g_ok = true;                // HOST: every leg so far held
std::string g_said;              // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_fromMs = 0; g_looked = false; g_moved = g_steps = 0.f; }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const std::string& s) { return kHead + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// This machine's Cookiers that are copies of the host's (`copies`) or its own: how many, and the first.
int Cookiers(bool copies, void*& first) {
    void* found[8];
    const int32_t n = ue_wrap::world_instances::Find(coop::cookier_sync::kCookierClass, found, 8);
    int count = 0;
    first = nullptr;
    for (int32_t i = 0; i < n; ++i) {
        if (coop::world_actor_sync::IsMirroredActor(found[i]) != copies) continue;
        if (!count++) first = found[i];
    }
    return count;
}

// This machine's own Cookier walks: on a client, one its save set going.
int OwnWalks() {
    void* own = nullptr;
    return Cookiers(false, own) && coop::cookier_sync::Shown(own) ? 1 : 0;
}

// The game's own flag that hides a whole actor, whatever its mesh says: 1 or 0, and -1 when it cannot be read.
int ActorHidden(void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!actor || !R::FindBoolProperty(R::ClassOf(actor), L"bHidden", off, mask) || off < 0) return -1;
    return (static_cast<const uint8_t*>(actor)[off] & mask) != 0 ? 1 : 0;
}

int Cookies() {
    void* found[64];
    return ue_wrap::world_instances::Find(L"prop_food_cookie1_C", found, 64);
}

template <class T>
T* Field(void* obj, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off >= 0 ? reinterpret_cast<T*>(static_cast<uint8_t*>(obj) + off) : nullptr;
}

float Dist(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

// HOST: the walk's point: kept in the path's first half (`end` false), so the walk goes on for as long as the drill needs,
// or put at the last. Kept that far from the last, as moves that fail at once run through several points inside one tick.
// False when the path is shorter than that.
bool Aim(void* cookier, bool end) {
    int32_t* const ind = Field<int32_t>(cookier, L"ind");
    uint8_t* const path = Field<uint8_t>(cookier, L"walkpath");
    int32_t n = 0;
    if (path) std::memcpy(&n, path + sizeof(void*), sizeof(n));  // a TArray's count
    if (!ind || n < 5) return false;
    if (end) *ind = n - 1;
    else if (*ind >= n / 2) *ind = 0;
    return true;
}

void Leg(const std::string& name, bool ok, const std::string& got) {
    g_ok = g_ok && ok;
    g_said += name + " " + got + (ok ? "; " : " WRONG; ");
}

// A walking copy's reading, against the host's Cookier now. `joined`: its save held the walk, so its own run must have been
// refused there.
void WalkLeg(const std::string& name, const std::string& got, void* cookier, bool joined) {
    int copies = 0, shown = 0, moved = 0, steps = 0, own_walks = 0, cookies = 0;
    unsigned long long refused = 0;
    FVector at{}, own{};
    const bool read = std::sscanf(got.c_str(), "%d shown %d moved %d steps %d own %d cookies %d at %f %f %f refused %llu", &copies,
                                  &shown, &moved, &steps, &own_walks, &cookies, &at.X, &at.Y, &at.Z, &refused) == 10 &&
                      E::TryGetActorLocation(cookier, own);
    const float d = read ? Dist(at, own) : -1.f;
    char tail[96];
    std::snprintf(tail, sizeof(tail), " (%.0f cm off, host's cookies %d, host's actor hidden %d)", d, Cookies(),
                  ActorHidden(cookier));
    Leg(name, read && copies == 1 && shown == 1 && moved == 1 && steps == 1 && own_walks == 0 && d <= kNearCm &&
                  (!joined || refused > 0), got + tail);
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    std::string rest, rest2;
    void* ck = nullptr;
    if (g_step == Step::Live || g_step == Step::Join || g_step == Step::End) {
        Cookiers(false, ck);
        const bool walks = ck && coop::cookier_sync::Shown(ck);
        if (!walks && g_step == Step::End) {
            DC::Say(W("host ended"));
            Next(Step::Gone);
            return;
        }
        if (!walks || !Aim(ck, g_step == Step::End)) return HostEnds(RV::Outcome::Invalid, g_said + "the host's own does not walk");
    }
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the walk");
        if (Cookiers(false, ck) != 1 || coop::cookier_sync::Shown(ck))
            return HostEnds(RV::Outcome::Invalid, "the map has no one hidden Cookier");
        ue_wrap::ParamFrame f(R::FindDispatchFunction(R::ClassOf(ck), L"runTrigger", nullptr));
        if (!f.valid() || !ue_wrap::Call(ck, f) || !coop::cookier_sync::Shown(ck))
            return HostEnds(RV::Outcome::Invalid, "the host's Cookier did not begin its walk");
        DC::Say(W("host walks"));
        Next(Step::Live);
        return;
    }
    case Step::Live:
        if (!DC::SeenRestOf(W("c1 live="), &rest)) return;
        WalkLeg("live, slot 1", rest, ck, false);
        if (!g_ok) return HostEnds(RV::Outcome::Fail, g_said);   // a wrong leg is the verdict: no later one is run
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 joined before slot 1's reading");
        Next(Step::Join);
        return;
    case Step::Join:
        if (!DC::SeenRestOf(W("c2 join="), &rest)) return;
        WalkLeg("join, slot 2", rest, ck, true);
        if (!g_ok) return HostEnds(RV::Outcome::Fail, g_said);
        Next(Step::End);
        return;
    case Step::Gone:
        if (!DC::SeenRestOf(W("c1 gone="), &rest) || !DC::SeenRestOf(W("c2 gone="), &rest2)) return;
        Leg("ended, slot 1", rest == "0", rest);
        Leg("ended, slot 2", rest2 == "0", rest2);
        return HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
    default:
        return;
    }
}

// True once `word` was seen `ms` ago.
bool Since(const char* word, uint64_t ms) {
    if (!g_fromMs && DC::SeenHas(W(word))) g_fromMs = ::GetTickCount64();
    return g_fromMs && ::GetTickCount64() - g_fromMs >= ms;
}

// CLIENT: the copies here, from a first look for kReadMs: shown, moved, its tick run, this machine's own walking, and the
// place. Called every tick; the last call says it.
void Read(const std::string& word) {
    void* c = nullptr;
    const int copies = Cookiers(true, c);
    FVector at{}, stepped{};
    if (c) {
        E::TryGetActorLocation(c, at);
        if (const FVector* const l = Field<FVector>(c, L"laststep")) stepped = *l;
    }
    if (!g_looked) {
        g_looked = true;
        g_place = at;
        g_stepped = stepped;
        g_fromMs = ::GetTickCount64();
        return;
    }
    g_moved = (std::max)(g_moved, Dist(at, g_place));
    g_steps = (std::max)(g_steps, Dist(stepped, g_stepped));
    if (::GetTickCount64() - g_fromMs < kReadMs) return;
    char line[192];
    std::snprintf(line, sizeof(line), "%d shown %d moved %d steps %d own %d cookies %d at %.0f %.0f %.0f refused %llu actor hidden %d", copies,
                  c && coop::cookier_sync::Shown(c) ? 1 : 0, g_moved > kMovedCm ? 1 : 0,
                  g_steps > kMovedCm ? 1 : 0, OwnWalks(), Cookies(), at.X, at.Y, at.Z,
                  static_cast<unsigned long long>(coop::spawn_authority::RefusalCount("cookier.run")), ActorHidden(c));
    DC::Say(W(word + "=") + line);
    Next(Step::Gone);
}

void ClientTick(uint8_t me) {
    if (!coop::players::Registry::Get().Local()) return;
    void* c = nullptr;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Live : me == 2 ? Step::Join : Step::Done);
        g_fromMs = me == 2 ? ::GetTickCount64() : 0;
        return;
    case Step::Live:
        if (g_looked || Since("host walks", kReadMs)) Read("c1 live");
        return;
    case Step::Join:
        if (g_looked || ::GetTickCount64() - g_fromMs >= kReadMs) Read("c2 join");
        return;
    case Step::Gone:
        if (!Since("host ended", kReadMs)) return;
        DC::Say(W("c" + std::to_string(me) + " gone=") + std::to_string(Cookiers(true, c)));
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    static uint64_t s_next = 0;
    if (::GetTickCount64() < s_next) return;
    s_next = ::GetTickCount64() + kTickMs;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    Next(Step::Arm);
    g_stepMs = 0;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::cookier_drill
