// coop/dev/prank_drill.cpp -- see coop/dev/prank_drill.h.

#include "coop/dev/prank_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace coop::dev::prank_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "prank";
constexpr const char* kHead    = "[PRANK-DRILL] ";
constexpr uint32_t kSettle     = 120;      // ticks from the host's word to a client's read: the cue has crossed
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

enum class Arm : uint8_t { Off, Alien, Join, Salt, Oil };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::prank_drill);
        return v == "alien" ? Arm::Alien : v == "join" ? Arm::Join : v == "salt" ? Arm::Salt : v == "oil" ? Arm::Oil : Arm::Off;
    }();
    return a;
}
const wchar_t* ClassOfArm(Arm a) { return a == Arm::Salt ? L"saltpile_C" : a == Arm::Oil ? L"grime_oil_C" : L"alienJump_C"; }
const char* EventOfArm(Arm a) { return a == Arm::Salt ? "salt" : a == Arm::Oil ? "oil" : "alienJump"; }

enum class Step : uint8_t { Arm, Born, Read, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
int g_before = 0;   // CLIENT: the salt piles or oil stains it held before the event: a save can hold some already

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void* First(const wchar_t* cls, int* count = nullptr) {
    void* one = nullptr;
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) { one = o; ++n; }
    if (count) *count = n;
    return one;
}
bool Hidden(void* a) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(a), L"bHidden", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(a)[off] & mask) != 0;
}
void WriteBool(void* a, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(a), name, off, mask) || off < 0) return;
    uint8_t* const b = static_cast<uint8_t*>(a) + off;
    *b = static_cast<uint8_t>(v ? (*b | mask) : (*b & ~mask));
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// The alien's own box, run as a player's entry does: it shows, sets canJump and hums. canJump is then cleared, so its
// throw (at the host's camera) does not hide and end it before the clients read it.
bool ShowByBox(void* alien) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(
        R::ClassOf(alien),
        L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature"));
    if (!f.valid() || !f.Set<void*>(L"OtherActor", coop::players::Registry::Get().Local()) || !ue_wrap::Call(alien, f)) return false;
    WriteBool(alien, L"canJump", false);
    return !Hidden(alien);
}

void HostTick(coop::net::Session* s, Arm arm) {
    std::string rest;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        bool fired = false;
        for (const auto& ev : coop::dev::event_trigger::Events())
            if (std::strcmp(ev.name, EventOfArm(arm)) == 0) fired = coop::dev::event_trigger::Trigger(ev);
        if (!fired) return HostEnds(RV::Outcome::Invalid, std::string("the eventer would not run ") + EventOfArm(arm));
        UE_LOGI("%shost: the eventer runs %s", kHead, EventOfArm(arm));
        Next(Step::Born);
        return;
    }
    case Step::Born: {
        void* const a = First(ClassOfArm(arm));
        if (!a) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the event's actor was never born on the host");
            return;
        }
        if (arm == Arm::Alien || arm == Arm::Join) {
            if (arm == Arm::Alien && !DC::SeenHas(W("c1 alien born"))) return;   // its copy stands on slot 1 before it shows
            if (!ShowByBox(a)) return HostEnds(RV::Outcome::Invalid, "the host's alien did not show by its box");
            UE_LOGI("%shost: the alien shows by its box", kHead);
        }
        if (arm != Arm::Join) DC::Say(W("host ready"));
        Next(Step::Read);
        return;
    }
    case Step::Read:
        if (arm == Arm::Join && s->IsSlotWorldReady(2) && !DC::SeenHas(W("host ready2"))) DC::Say(W("host ready2"));
        if (DC::SeenRestOf(W("c read "), &rest)) {
            const bool pass = arm == Arm::Salt || arm == Arm::Oil ? (rest.rfind("count=", 0) == 0 && std::atoi(rest.c_str() + 6) > 0)
                              : arm == Arm::Join                 ? rest.rfind("hidden=0", 0) == 0
                                                                 : rest.rfind("hidden=0", 0) == 0 && rest.find(" refused=0") == std::string::npos;
            return HostEnds(pass ? RV::Outcome::Pass : RV::Outcome::Fail, std::string("the host's ") + EventOfArm(arm) + ": " +
                                                                              (arm == Arm::Join ? "the joiner's" : "slot 1's") + " copy " + rest);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client's read never came");
        return;
    default:
        return;
    }
}

void ClientTick(uint8_t me, Arm arm) {
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        First(ClassOfArm(arm), &g_before);
        if (me == 1) DC::Say(W("c1 ready"));
        Next(Step::Born);
        return;
    case Step::Born:
        if (arm == Arm::Alien && me == 1 && First(L"alienJump_C")) {
            DC::Say(W("c1 alien born"));
            Next(Step::Read);
        } else if (arm != Arm::Alien) {
            Next(Step::Read);
        }
        return;
    case Step::Read: {
        const bool mine = arm == Arm::Join ? me == 2 : me == 1;
        if (!mine || !DC::SeenHas(arm == Arm::Join ? W("host ready2") : W("host ready")) || ++g_ticks < kSettle) return;
        int n = 0;
        void* const a = First(ClassOfArm(arm), &n);
        std::string what;
        if (arm == Arm::Salt || arm == Arm::Oil) what = "count=" + std::to_string(n - g_before) + " (new; " + std::to_string(n) + " in all)";
        else if (!a) what = "hidden=none (no copy)";
        else what = std::string("hidden=") + (Hidden(a) ? "1" : "0") + " refused=" +
                    std::to_string(coop::spawn_authority::RefusalCount("alienJump.ReceiveBeginPlay"));
        UE_LOGI("%sclient: %s", kHead, what.c_str());
        DC::Say(W("c read ") + what);
        Next(Step::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == coop::net::Role::Host) HostTick(s, arm);
    else ClientTick(coop::players::Registry::Get().LocalPeerId(), arm);
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::prank_drill
