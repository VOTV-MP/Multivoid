// coop/dev/night_events_drill.cpp -- see coop/dev/night_events_drill.h.

#include "coop/dev/night_events_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::night_events_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "night";
constexpr const char* kHead    = "[NIGHT-DRILL] ";
constexpr uint64_t kStandMs    = 18000;    // the boar's birth, a few of its copy's own senses and the door's place cross
constexpr uint64_t kBoundMs    = 180000;   // any wait; past it the run says INVALID
constexpr float kSameCm = 60.0f;

constexpr const wchar_t* kBoar = L"grayboar_C";
constexpr const wchar_t* kDoor = L"TheDoor_C";

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::night_events_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Stand, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
ue_wrap::CachedObjRef g_boar;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }

void* First(const wchar_t* cls, int* count = nullptr) {
    void* first = nullptr;
    for (void* o : R::FindObjectsByClass(cls)) {
        if (!o || !R::IsLive(o) || R::IsDefaultObject(o)) continue;
        if (!first) first = o;
        if (count) ++*count;
    }
    return first;
}

int BoolOf(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) ? 1 : 0;
}

// What this machine's world shows, one line of numbers.
struct Seen {
    int boars = 0, door = -1;
    float x = 0.f, y = 0.f;
    int mind = 0;   // the times a boar's own mind was refused here
};

Seen Look() {
    Seen s;
    First(kBoar, &s.boars);
    void* const door = First(kDoor);
    FVector at{};
    if (door && E::TryGetActorLocation(door, at)) {
        s.door = BoolOf(door, L"moveDir");
        s.x = at.X;
        s.y = at.Y;
    }
    s.mind = static_cast<int>(coop::spawn_authority::RefusalCount("grayboar.senseUpdate"));
    return s;
}

std::string Line(const Seen& s) {
    char line[160];
    std::snprintf(line, sizeof line, "boars=%d door=%d,%.0f,%.0f mind=%d", s.boars, s.door, s.x, s.y, s.mind);
    return line;
}

bool Parse(const std::string& line, Seen& s) {
    return std::sscanf(line.c_str(), "boars=%d door=%d,%f,%f mind=%d", &s.boars, &s.door, &s.x, &s.y, &s.mind) == 5;
}

// The host's boar is the drill's own: it goes with the verdict.
void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    if (void* const boar = g_boar.Get()) E::DestroyActor(boar);
    g_boar.Reset();
    Next(Step::Done);
}

bool StandAll() {
    const coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const door = First(kDoor);
    FVector g{}, at{};
    if (!rp || !rp->valid() || !door || !E::TryGetActorLocation(rp->GetActor(), g) || !E::TryGetActorLocation(door, at)) return false;
    g_boar.Set(ue_wrap::item_spawn::Spawn(kBoar, FVector{g.X - 8000.f, g.Y, g.Z + 200.f}));   // past its sight of anyone
    E::SetActorLocation(door, FVector{at.X + 700.f, at.Y + 300.f, at.Z});
    ue_wrap::component_calls::CallParamlessNamed(door, L"open");
    return g_boar.Get() && BoolOf(door, L"moveDir") == 1;
}

void Judge(const std::string& line) {
    Seen there;
    if (!Parse(line, there)) return HostEnds(RV::Outcome::Invalid, "slot 1's report does not read: " + line);
    const Seen here = Look();
    const bool boars = here.boars == there.boars && there.mind > 0;
    const bool door = here.door >= 0 && here.door == there.door && std::fabs(here.x - there.x) < kSameCm &&
                      std::fabs(here.y - there.y) < kSameCm;
    char why[320];
    std::snprintf(why, sizeof why, "boars=%d door=%d | host %s | slot 1 %s", boars, door, Line(here).c_str(), line.c_str());
    HostEnds(boars && door ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, "a step passed its bound (" + std::to_string(static_cast<int>(g_step)) + ")");
    if (g_step == Step::Arm) {
        const coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready") || !rp ||
            !rp->valid() || !rp->HasPose())
            return;
        if (!StandAll()) return HostEnds(RV::Outcome::Invalid, "the boar was not born or the door did not open");
        UE_LOGI("%shost: the stand is up", kHead);
        return Next(Step::Stand);
    }
    if (g_step == Step::Stand && InStep() >= kStandMs) {
        DC::Say(std::string(kHead) + "host stands");
        return Next(Step::Await);
    }
    std::string rest;
    if (g_step == Step::Await && DC::SeenRestOf(std::string(kHead) + "c1 read ", &rest)) Judge(rest);
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(std::string(kHead) + "c1 ready");
        return Next(Step::Stand);
    }
    if (g_step != Step::Stand || !DC::SeenHas(std::string(kHead) + "host stands")) return;
    const std::string line = Line(Look());
    UE_LOGI("%sclient: %s", kHead, line.c_str());
    DC::Say(std::string(kHead) + "c1 read " + line);
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    g_boar.Reset();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
}

}  // namespace coop::dev::night_events_drill
