// coop/dev/shared_things_acts.cpp -- see shared_things_acts.h.

#include "shared_things_acts.h"

#include "coop/commands/command_sync.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/event_box_authority.h"
#include "coop/world/level_things.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <cstring>

namespace coop::dev::shared_things_acts {
namespace {

namespace E  = ue_wrap::engine;
namespace G  = coop::permissions::grants;
namespace LT = coop::level_things;
namespace R  = ue_wrap::reflection;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kHotKelvin = 3000.f;   // what the tool gives the meal
constexpr float kWarmKelvin = 500.f;   // and what a meal it was given to reads above
constexpr int32_t kGiftEntry = 4429;   // the gamemode's graph after its roll said yes
constexpr int32_t kRecord = 77777;     // the round the guest ends
constexpr uint32_t kWarpOpen = 1u << 9;

bool g_home = false;
FVector g_homeAt{};
bool g_scared = false;      // the spawner was run here
bool g_ownMannequin = false;
bool g_wasHot = false;      // the meal cools by itself: what counts is that it was hot here

void* Me() { return coop::players::Registry::Get().Local(); }

template <class T>
bool Put(void* obj, const wchar_t* name, const T& v) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return off >= 0;
}

bool RunGraph(void* obj, const wchar_t* graph, int32_t entry) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), graph));
    return f.valid() && f.Set<int32_t>(L"EntryPoint", entry) && ue_wrap::Call(obj, f);
}

bool Aim(void* gun, void* thing) {
    FVector at{};
    return thing && E::TryGetActorLocation(thing, at) && ue_wrap::hit_result::WriteField(gun, L"outHit", thing, E::RootComponentOf(thing), at);
}
bool RunTool(void* tool, const wchar_t* fn, void* gun) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(tool), fn));
    return f.valid() && f.Set<void*>(L"toolgun", gun) && ue_wrap::Call(tool, f);
}

// A place with no room for the body refuses the teleport: the body is set there then, for the press alone.
bool Go(const FVector& at) { return Me() && (E::TeleportTo(Me(), at, FRotator{}) || E::SetActorLocation(Me(), at)); }

}  // namespace

bool Press(void* gun, const wchar_t* tool, void* thing) {
    const std::wstring leaf = std::wstring(L"tool_") + tool;
    void* const cls = ue_wrap::asset_load::LoadObjectByPath((L"/Game/objects/" + leaf + L"." + leaf + L"_C").c_str());
    FVector at{};
    if (!gun || !cls || !Put(gun, L"player", Me()) || !Aim(gun, thing) || !E::TryGetActorLocation(thing, at)) return false;
    void* const t = E::SpawnActor(cls, at);
    if (!t) return false;
    Put(t, L"foodTemp", kHotKelvin);
    return RunTool(t, L"init", gun);
}

bool GoTo(LT::Kind kind) {
    if (!g_home) g_home = Me() && E::TryGetActorLocation(Me(), g_homeAt);
    void* const thing = LT::dev::First(kind);
    FVector at{};
    return !thing || (E::TryGetActorLocation(thing, at) && Go(FVector{at.X + 100.f, at.Y, at.Z + 120.f}));
}
bool GoHome() { return !g_home || Go(g_homeAt); }

bool Use(LT::Kind kind) {
    void* const thing = LT::dev::First(kind);
    FVector at{};
    if (!thing) return true;
    if (kind == LT::Kind::Candle) return ue_wrap::component_calls::CallParamlessNamed(thing, L"attemptIgnite");
    E::TryGetActorLocation(thing, at);
    return ue_wrap::prop_use::CallActionOptionIndex(thing, Me(), nullptr, at, 4, nullptr);
}

bool PlayArcade() {
    void* const arcade = LT::dev::First(LT::Kind::Arcade);
    return !arcade || (Put(arcade, L"score", kRecord) && ue_wrap::component_calls::CallParamlessNamed(arcade, L"died"));
}

bool Roll(void* dough) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(dough), L"damageByPlayer"));
    return f.valid() && f.Set<void*>(L"player", Me()) && f.Set<float>(L"damage", 1.f) && ue_wrap::Call(dough, f);
}

// The graph asks its bed for a place alone, so the sleeper's own body stands for one.
bool Gift() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"bed") : -1;
    if (off < 0 || !Me()) return false;
    void*& bed = *reinterpret_cast<void**>(static_cast<uint8_t*>(gm) + off);
    void* const was = bed;
    bed = Me();
    const bool ran = RunGraph(gm, L"ExecuteUbergraph_mainGamemode", kGiftEntry);
    bed = was;
    return ran;
}

bool Scare() {
    for (void* const t : R::FindObjectsByClass(L"trigger_spawnProp_C")) {
        if (!t || !R::IsLive(t) || !R::NameStartsWith(R::NameOf(t), L"trigger_spawnProp2")) continue;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(t), L"runTrigger"));
        if (!f.valid() || !f.Set<void*>(L"owner", t) || !ue_wrap::Call(t, f)) return false;
        g_scared = true;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(t), L"spawned");
        void* const made = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(t) + off) : nullptr;
        g_ownMannequin = made && R::IsLive(made);
        return g_ownMannequin;
    }
    return false;
}

void GrantSandbox(bool on) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(1);
    if (!row.occupied()) return;
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::SandboxMenu)].node;
    const std::string head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    coop::command_sync::Submit(on ? head + "set " + node + " true" : head + "unset " + node);
}

void WatchHeat(void* meal, bool host) {
    ue_wrap::food::Condition now;
    // The host's own food tick can burn the meal up in the very tick it was heated: one that stood and is gone was hot.
    static bool s_stood = false;
    if (host && s_stood && !meal) g_wasHot = true;
    s_stood = s_stood || meal != nullptr;
    if (!g_wasHot && meal && ue_wrap::food::Read(meal, now) && now.temperature > kWarmKelvin) g_wasHot = true;
}

std::string Words() {
    FVector at{};
    std::string out = "-";
    if (LT::dev::GraffitiAt(at)) out = std::to_string(std::lround(at.X)) + "," + std::to_string(std::lround(at.Y)) + "," + std::to_string(std::lround(at.Z));
    return out + (g_wasHot ? " hot" : " cold");
}

std::string Missing(bool guest) {
    std::string out;
    if (!g_wasHot) out += " heat";
    if (LT::dev::First(LT::Kind::Candle) && LT::dev::Read(LT::Kind::Candle).on == 0) out += " candle";
    if (LT::dev::First(LT::Kind::Rack) && LT::dev::StateOf(LT::Kind::Rack) != kBottles - 1) out += " rack";
    if (LT::dev::First(LT::Kind::Warp) && !(LT::dev::StateOf(LT::Kind::Warp) & kWarpOpen)) out += " warp";
    if (LT::dev::First(LT::Kind::Arcade) && LT::dev::StateOf(LT::Kind::Arcade) < static_cast<uint32_t>(kRecord)) out += " record";
    if (!guest) return out;
    if (LT::dev::BonesSeen() == 0) out += " bones";
    if (coop::spawn_authority::RefusalCount("goldenIngot.ReceiveTick") == 0) out += " ingot";
    if (!g_scared || g_ownMannequin || coop::event_box_authority::DevScareRefusals() == 0) out += " scare";
    return out;
}

}  // namespace coop::dev::shared_things_acts
