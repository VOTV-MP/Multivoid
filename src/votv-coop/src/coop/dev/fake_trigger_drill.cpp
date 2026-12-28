// coop/dev/fake_trigger_drill.cpp -- see coop/dev/fake_trigger_drill.h.

#include "coop/dev/fake_trigger_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/interactables/serverbox_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::fake_trigger_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::serverbox;

constexpr const char* kVerdict = "faketrigger";
constexpr const char* kHead    = "[FAKETRIG-DRILL] ";
constexpr uint64_t kBodyMs     = 3000;     // at the trigger, until its body stands there on the host too
constexpr uint64_t kAnswerMs   = 4000;     // the ask, the host's break and its rows
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr int kWalkS           = 150;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::fake_trigger_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Walk, Stand, Await, Answer, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;   // CLIENT
int32_t g_dish = -1;                                           // HOST

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
uint64_t Since() { return ::GetTickCount64() - g_stepMs; }

void* Field(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

int32_t DishIndex(void* dish) {
    const int32_t off = dish ? R::FindPropertyOffset(R::ClassOf(dish), L"index") : -1;
    int32_t v = -1;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(dish) + off, sizeof(v));
    return v;
}

void* Trigger() {
    void* found[8];
    const int32_t n = ue_wrap::world_instances::Find(L"trigger_fakeLmaos_C", found, 8);
    for (int32_t i = 0; i < n; ++i)
        if (found[i] && R::IsLive(found[i]) && Field(found[i], L"dish")) return found[i];
    return nullptr;
}

float Calibration(int32_t index) {
    ue_wrap::dish::DishCalibration rows[64];
    const int32_t n = ue_wrap::dish::ReadCalibrations(rows, 64);
    for (int32_t i = 0; i < n; ++i)
        if (rows[i].index == index) return rows[i].value;
    return -1.f;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        void* const dish = Field(Trigger(), L"dish");
        void* const server = Field(dish, L"server");
        g_dish = DishIndex(dish);
        if (!server || g_dish < 0) return HostEnds(RV::Outcome::Invalid, "no fakeGrays trigger with a dish and a server");
        if (SB::ReadIsBroken(server)) SB::CallFix(server);
        // The game rolls a break against the box's upgrades: with none it is certain, but for a `$srv` floppy.
        int32_t had = -1, has = -1;
        if (!SB::ReadUpgrades(server, had) || (had != 0 && !SB::WriteUpgrades(server, 0)) || !SB::ReadUpgrades(server, has) ||
            has != 0)
            return HostEnds(RV::Outcome::Invalid, "the server's upgrades did not come off");
        if (Calibration(g_dish) == 0.f) ue_wrap::dish::WriteCalibration(g_dish, 0.5f);
        UE_LOGI("%shost: dish %d's server fixed (%d), its %d upgrade(s) taken off, calibration %.2f", kHead, g_dish,
                SB::ReadIsBroken(server) ? 0 : 1, had, Calibration(g_dish));
        DC::Say(std::string(kHead) + "host armed");
        Next(Step::Await);
        return;
    }
    case Step::Await:
        if (DC::SeenHas(std::string(kHead) + "c1 walk failed")) return HostEnds(RV::Outcome::Invalid, "slot 1 never reached the trigger");
        if (DC::SeenHas(std::string(kHead) + "c1 ran")) { Next(Step::Answer); return; }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never ran the trigger");
        return;
    case Step::Answer: {
        if (Since() < kAnswerMs) return;
        void* const server = Field(Field(Trigger(), L"dish"), L"server");
        const bool broken = server && SB::ReadIsBroken(server);
        const float cal = Calibration(g_dish);
        if (!broken && coop::serverbox_sync::LaneCounts().triggersRun > 0)
            return HostEnds(RV::Outcome::Invalid, "the ask ran and the server was spared: it holds a $srv floppy");
        return HostEnds(broken && cal == 0.f ? RV::Outcome::Pass : RV::Outcome::Fail,
                        "dish " + std::to_string(g_dish) + ": the host's server broken=" + std::to_string(broken ? 1 : 0) +
                            ", calibration " + std::to_string(cal));
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Walk);
        return;
    case Step::Walk: {
        if (!g_walk) {
            if (!DC::SeenHas(std::string(kHead) + "host armed")) return;
            ue_wrap::FVector at{};
            void* const trig = Trigger();
            if (!trig || !E::TryGetActorLocation(trig, at)) {
                DC::Say(std::string(kHead) + "c1 walk failed");
                Next(Step::Done);
                return;
            }
            g_walk = coop::director::StartBackgroundWalk(at, 300.f, kWalkS);
            UE_LOGI("%sclient: walking to the trigger at (%.0f, %.0f, %.0f)", kHead, at.X, at.Y, at.Z);
            return;
        }
        const int st = g_walk->state.load();
        if (st == 0) return;
        if (st != 1) {
            DC::Say(std::string(kHead) + "c1 walk failed");
            Next(Step::Done);
            return;
        }
        Next(Step::Stand);
        return;
    }
    case Step::Stand: {
        if (Since() < kBodyMs) return;
        void* const trig = Trigger();
        ue_wrap::ParamFrame f(trig ? R::FindDispatchFunctionCached(R::ClassOf(trig), L"runTrigger") : nullptr);
        const bool ran = f.valid() && f.Set<void*>(L"owner", coop::players::Registry::Get().Local()) &&
                         f.Set<int32_t>(L"index", 0) && ue_wrap::Call(trig, f);
        UE_LOGI("%sclient: the trigger's runTrigger (ran=%d)", kHead, ran ? 1 : 0);
        DC::Say(std::string(kHead) + (ran ? "c1 ran" : "c1 walk failed"));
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
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_dish = -1;
}

}  // namespace coop::dev::fake_trigger_drill
