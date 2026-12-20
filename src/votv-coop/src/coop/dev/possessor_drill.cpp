// coop/dev/possessor_drill.cpp -- see coop/dev/possessor_drill.h.

#include "coop/dev/possessor_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::possessor_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "possessor";
constexpr const char* kHead    = "[POSSESSOR-DRILL] ";
constexpr uint32_t kSettle     = 600;      // ticks after slot 1's calls: a dig they made would stand by then
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::possessor_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Read, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;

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
bool RunNoArgs(void* obj, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    return f.valid() && ue_wrap::Call(obj, f);
}

void HostTick() {
    std::string rest;
    if (DC::SeenRestOf(W("c1 refused="), &rest)) {
        const unsigned long refused = std::strtoul(rest.c_str(), nullptr, 10);
        const size_t d = rest.find(" digs=");
        const unsigned long digs = d == std::string::npos ? 1 : std::strtoul(rest.c_str() + d + 6, nullptr, 10);
        RV::Say(kVerdict, refused >= 2 && digs == 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                "slot 1 ran its own possessor's manualSpawnMurderfur and possssss: refused %lu (want 2), its murderfur digs %lu (want 0)",
                refused, digs);
        Next(Step::Done);
        return;
    }
    if (DC::SeenRestOf(W("c1 invalid "), &rest)) {
        RV::Say(kVerdict, RV::Outcome::Invalid, "client: %s", rest.c_str());
        Next(Step::Done);
        return;
    }
    if (Expired()) {
        RV::Say(kVerdict, RV::Outcome::Invalid, "the client never reported");
        Next(Step::Done);
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        void* const p = First(L"kerfusPossessor_C");
        if (!p) {
            if (Expired()) {
                DC::Say(W("c1 invalid this world holds no kerfus possessor"));
                Next(Step::Done);
            }
            return;
        }
        const bool a = RunNoArgs(p, L"manualSpawnMurderfur");
        const bool b = RunNoArgs(p, L"possssss");
        UE_LOGI("%sclient: its possessor's manualSpawnMurderfur (%d) and possssss (%d) called", kHead, a ? 1 : 0, b ? 1 : 0);
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read || ++g_ticks < kSettle) return;
    int digs = 0;
    First(L"murderKerfuroDig_C", &digs);
    const uint64_t refused = coop::spawn_authority::RefusalCount("kerfusPossessor.manualSpawnMurderfur") +
                             coop::spawn_authority::RefusalCount("kerfusPossessor.possssss");
    DC::Say(W("c1 refused=") + std::to_string(refused) + " digs=" + std::to_string(digs));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) {
        if (coop::host_world_settle::Settled()) HostTick();
    } else {
        ClientTick(coop::players::Registry::Get().LocalPeerId());
    }
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::possessor_drill
