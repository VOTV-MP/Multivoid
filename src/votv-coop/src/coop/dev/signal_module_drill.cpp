// coop/dev/signal_module_drill.cpp -- see coop/dev/signal_module_drill.h.

#include "coop/dev/signal_module_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/item_tables.h"
#include "coop/items/signal_module.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_stick_sync.h"
#include "coop/props/prop_wire_parity.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/coord_tower.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace coop::dev::signal_module_drill {
namespace {

namespace CT = ue_wrap::coord_tower;
namespace E  = ue_wrap::engine;
namespace pf = coop::net::propspawn_flags;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SM = coop::signal_module;
namespace WK = coop::voice::walkie;

constexpr const char* kTag = "signal-module";
constexpr ULONGLONG kSettleMs = 15000, kStepMs = 2500;      // a step is two of the field's reads
constexpr ULONGLONG kClientBoundMs = 90000;                 // for the client's each wait
constexpr int       kPairBreakStep = 7;                     // the steps the host leaves the client to read it hung

int g_step = 0, g_failed = 0;
ULONGLONG g_at = 0;
void* g_tower = nullptr;
void* g_module = nullptr;
ue_wrap::FVector g_foot{};

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::signal_module_drill);
    return mode;
}

void Judge(bool ok, const char* step) {
    if (!ok) ++g_failed;
    const coop::voice::RadioField f = WK::Field();
    UE_LOGI("signal-module-drill: %s %s: %d module(s) in the field, %.3f lost by the tower", ok ? "ok" : "FAIL", step, f.modules,
            coop::voice::RadioLossAt(f, g_foot.X, g_foot.Y, g_foot.Z));
}

// The field as `modules` working ones make it, the tower the player would stand by being the drill's.
bool Reads(int modules) {
    const coop::voice::RadioField f = WK::Field();
    const float loss = coop::voice::RadioLossAt(f, g_foot.X, g_foot.Y, g_foot.Z);
    return f.known && f.modules == modules && (modules ? std::fabs(loss - coop::voice::kModuleLeast) < 0.01f : loss > 0.5f);
}

bool FindTower() {
    void* towers[SM::kTowers] = {};
    if (CT::ReadAll(towers, SM::kTowers) != SM::kTowers) return false;
    g_tower = towers[0];
    return E::TryGetActorLocation(g_tower, g_foot);
}

void SetBroken(bool broken) {
    CT::WriteBroken(g_tower, broken);
    CT::UpdBroken(g_tower);
}

void SetName(void*, void* actor) {
    const int32_t at = R::FindPropertyOffset(R::ClassOf(actor), L"Name");
    if (at >= 0) *reinterpret_cast<R::FName*>(static_cast<uint8_t*>(actor) + at) = coop::item_tables::Name(L"signalmodule");
}

// Over the platform's floor, off its middle, with its back to the floor.
bool SpawnOverPlatform() {
    ue_wrap::FVector at{};
    if (!SM::PlatformOf(g_tower, at)) return false;
    at.X += 320.f;
    at.Y += 320.f;
    at.Z += Mode() == "pair_red" ? 100.f : 3.f;   // near a surface the game sticks a new one by itself
    g_module = ue_wrap::item_spawn::Spawn(L"prop_wallsign_C", at, &SetName);
    ue_wrap::FRotator down{};
    down.Roll = -90.f;   // the back, its -Y, to the floor
    return g_module && E::TeleportTo(g_module, at, down);
}

bool Stick() {
    coop::prop_stick_sync::ConvergeStuck(g_module, static_cast<uint8_t>(pf::kLiveState | pf::kFrozen));
    return (coop::prop_wire_parity::FlagBitsOf(g_module) & pf::kFrozen) != 0;
}

bool Lower(float by) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(g_module, at)) return false;
    at.Z -= by;
    return E::SetActorLocation(g_module, at);
}

// True when the host has nothing more to do.
bool HostStep(bool alone) {
    switch (g_step++) {
    case 0:
        if (!FindTower()) {
            --g_step;
            return false;
        }
        SetBroken(false);
        return false;
    case 1:
        Judge(Reads(0), "with none");
        Judge(SpawnOverPlatform(), "one is over the platform");
        return false;
    case 2:
        if (Mode() == "pair_red") return true;
        Judge(Stick(), "the game's own component holds it");
        return false;
    case 3:
        Judge(Reads(1), "hung on the tower it works");
        if (alone) SetBroken(true);
        return false;
    case 4:
        if (!alone) return false;
        Judge(Reads(0), "a broken tower stops it");
        SetBroken(false);
        return false;
    case 5:
        if (!alone) return false;
        Judge(Reads(1), "the tower mended, it works again");
        Judge(Lower(2000.f), "it is put halfway down the tower");
        return false;
    case 6:
        if (!alone) return false;
        Judge(Reads(0), "under the platform it does nothing");
        Judge(Lower(-2000.f), "it is put back");
        return false;
    case kPairBreakStep:
        Judge(Reads(1), "on the platform it works");
        if (alone) Judge(coop::prop_stick_sync::ReplayUnstick(g_module), "it is taken off");
        else SetBroken(true);
        return false;
    default:
        Judge(Reads(0), alone ? "taken off, it does nothing" : "a broken tower stops it");
        return true;
    }
}

// The client reads its own copy of the world: the module hung, then the tower broken under it.
bool ClientStep(ULONGLONG now) {
    static ULONGLONG s_since = 0;
    if (!s_since) s_since = now;
    if (!g_tower && !FindTower()) return false;
    const bool late = now - s_since > kClientBoundMs;
    if (!Reads(g_step == 0 ? 1 : 0) && !late) return false;
    Judge(!late, g_step == 0 ? "the client reads it hung on the tower" : "the client reads the tower broken");
    s_since = now;
    return late || ++g_step == 2;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static bool sDone = false;
    if (Mode() == "off" || sDone || !session || !session->running() || !coop::players::Registry::Get().Local()) return;
    const bool host = session->role() == coop::net::Role::Host, alone = Mode() == "on" || Mode() == "red";
    if (!SM::Installed() || !WK::Needed()) return;
    if (host ? Mode().rfind("pair", 0) == 0 && !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady()) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_at) g_at = now + kSettleMs;
    if (now < g_at) return;
    // Hung before the client came, the module stays hung until the client is in.
    if (host && Mode() == "join" && g_step == kPairBreakStep && !session->AnyWorldReadyPeer()) {
        g_at = now + 4 * kStepMs + kSettleMs;
        return;
    }
    g_at = now + (host ? kStepMs : 200);
    sDone = host ? HostStep(alone) : ClientStep(now);
    if (!sDone) return;
    if (host && !alone) UE_LOGI("signal-module-drill: the host is through, %d failed; the client judges", g_failed);
    else RV::Say(kTag, g_failed ? RV::Outcome::Fail : RV::Outcome::Pass, "%d failed", g_failed);
}

}  // namespace coop::dev::signal_module_drill
