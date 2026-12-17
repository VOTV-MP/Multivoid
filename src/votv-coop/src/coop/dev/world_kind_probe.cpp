// coop/dev/world_kind_probe.cpp -- see coop/dev/world_kind_probe.h.

#include "coop/dev/world_kind_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::dev::world_kind_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace ws = ue_wrap::world_singleton;
namespace GM = ue_wrap::game_mode;
namespace P = ue_wrap::profile;

UE_FACT_FN(kRowBeginPlay, "dev.world_kind_probe", L"mainGamemode_C", L"ReceiveBeginPlay", Declared);
constexpr int kTag = 0x574B5031;  // 'WKP1'

// 0 = not armed, 1 = armed and the watch not settled, 2 = live and the gamemode already up logged, -1 = refused or dead.
int g_state = 0;

// The row, read once and shared by Tick and CensusIfOn.
bool RowOn() {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::world_kind_probe);
    return s_on;
}

// `obj`'s class and its ancestors, nearest first, as one text.
std::wstring ClassChain(void* obj) {
    std::wstring chain;
    int hops = 0;
    for (void* c = R::ClassOf(obj); c && hops < 16; c = R::SuperStructOf(c), ++hops) {
        if (!chain.empty()) chain += L" < ";
        chain += R::ToString(R::NameOf(c));
    }
    return chain;
}

// A bool member of `obj` as "1", "0" or "?" when the class has no such member.
const char* BoolMember(void* obj, const wchar_t* member) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), member, off, mask)) return "?";
    return (*(static_cast<const uint8_t*>(obj) + off) & mask) ? "1" : "0";
}

// What the game keeps of its save at this world: the gamemode's `editor` (its no-save branch sets it), and the GameInstance's
// slot name and whether it holds a save object. Reads only.
std::string SaveState(void* gamemode) {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    std::string slot = "?", save = "?";
    if (gi) {
        const int32_t slotOff = R::FindPropertyOffset(R::ClassOf(gi), L"slotName");
        if (slotOff >= 0) slot = ue_wrap::field_io::ReadFStringAt(gi, slotOff).empty() ? "empty" : "set";
        const int32_t saveOff = R::FindPropertyOffset(R::ClassOf(gi), L"save_gameInst");
        if (saveOff >= 0) {
            void* const s = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gi) + saveOff);
            save = (s && R::IsLive(s)) ? "valid" : "none";
        }
    }
    return std::string("editor=") + BoolMember(gamemode, L"editor") + " slotName=" + slot + " save_gameInst=" + save;
}

// The actors of `world` counted by class, as one line: the total and the top 25 classes. One pass over the whole object
// array on the game thread, run once per call under the row only (a hand-written loop, so no finder's walk is counted).
// The physics-simulating count is not taken: it needs each actor's root component and its body instance, which nothing
// here resolves.
void Census(const char* when, void* world) {
    if (!world || !R::IsLive(world)) return;
    void* const actorBase = R::FindClass(P::name::ActorClass);
    if (!actorBase) {
        UE_LOGW("world_kind_probe: census %s: the Actor class is not resolved", when);
        return;
    }
    std::unordered_map<void*, int> isActorClass;   // class -> 1 an actor class, 0 not
    std::unordered_map<void*, int> perClass;       // actor class -> live actors of the world
    int total = 0;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const obj = R::ObjectAt(i);
        if (!obj) continue;
        void* const cls = R::ClassOf(obj);
        if (!cls) continue;
        auto it = isActorClass.find(cls);
        if (it == isActorClass.end())
            it = isActorClass.emplace(cls, R::IsDescendantOfAny(cls, &actorBase, 1, 32) ? 1 : 0).first;
        if (it->second == 0) continue;
        if (!R::IsLive(obj) || ue_wrap::world_identity::WorldOf(obj) != world) continue;
        ++perClass[cls];
        ++total;
    }
    std::vector<std::pair<int, void*>> ranked;
    ranked.reserve(perClass.size());
    for (const auto& kv : perClass) ranked.emplace_back(kv.second, kv.first);
    const size_t top = std::min<size_t>(25, ranked.size());
    std::partial_sort(ranked.begin(), ranked.begin() + top, ranked.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
    std::string list;
    for (size_t k = 0; k < top; ++k) {
        if (k) list += ", ";
        const std::wstring name = R::ToString(R::NameOf(ranked[k].second));
        list += std::string(name.begin(), name.end()) + "=" + std::to_string(ranked[k].first);
    }
    UE_LOGI("world_kind_probe: census %s world '%ls': %d actors; %s", when, R::ToString(R::NameOf(world)).c_str(), total,
            list.c_str());
}

// One world's line. `gamemode` is the mainGamemode_C that began play (or is up); the world is the one its outer chain
// names, and the authority is what that world's own AuthorityGameMode member holds, not what the mod's singleton found.
void Say(void* gamemode, const char* when) {
    if (!gamemode || !R::IsLive(gamemode)) return;
    void* const world = ue_wrap::world_identity::WorldOf(gamemode);
    if (!world || !R::IsLive(world)) {
        UE_LOGW("world_kind_probe: gamemode %p (%s) names no live world", gamemode, when);
        return;
    }
    const std::wstring name = R::ToString(R::NameOf(world));
    const int32_t authOff = R::FindPropertyOffset(R::ClassOf(world), L"AuthorityGameMode");
    void* authority = authOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(world) + authOff) : nullptr;
    if (authority && !R::IsLive(authority)) authority = nullptr;
    const ue_wrap::world_identity::WorldKind kind = ue_wrap::world_identity::KindOfWorldOf(gamemode);
    const char* const kindText = kind == ue_wrap::world_identity::WorldKind::Gameplay ? "Gameplay"
                                 : kind == ue_wrap::world_identity::WorldKind::Other ? "Other" : "Unknown";
    const int mode = GM::ReadLocal();
    UE_LOGI("world_kind_probe: world '%ls' (world_identity kind %s) -- authority %p%s, class chain [%ls], isMainMenu=%s; the "
            "gamemode that began play %p is %s authority, isMainMenu=%s; game mode %d (%s); save state: %s [%s]",
            name.c_str(), kindText, authority, authority ? "" : " (none read)",
            authority ? ClassChain(authority).c_str() : L"-", BoolMember(authority, L"isMainMenu"), gamemode,
            gamemode == authority ? "the" : "NOT the", BoolMember(gamemode, L"isMainMenu"), mode,
            GM::NameOrOrdinal(mode).c_str(), SaveState(gamemode).c_str(), when);
    Census(when, world);
}

// The POST of the gamemode's begin play: the body has run, so isMainMenu and the game mode are as the world will keep them.
void OnBeginPlayPost(const sg::Call& call) { Say(call.object, "after begin play"); }

}  // namespace

void Tick() {
    if (!RowOn()) return;
    if (g_state == 0 && sg::IsInstalled()) {
        sg::Acquire("world_kind_probe");
        g_state = sg::WatchName(kRowBeginPlay, kTag, nullptr, &OnBeginPlayPost) ? 1 : -1;
        if (g_state < 0) UE_LOGE("world_kind_probe: the gate refused the watch on mainGamemode_C::ReceiveBeginPlay");
    }
    if (g_state != 1) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowBeginPlay, kTag)) return;
    if (!sg::NameWatchLive(kRowBeginPlay, kTag)) {
        UE_LOGE("world_kind_probe: the watch on mainGamemode_C::ReceiveBeginPlay is dead");
        g_state = -1;
        return;
    }
    g_state = 2;
    // The gamemode that began play before the watch was live is read once, here, so the world already up is named too.
    Say(ws::Gamemode(), "up before the watch was live");
}

void CensusIfOn(const char* when) {
    if (!RowOn()) return;
    Census(when, ue_wrap::world_identity::CurrentWorld());
}

}  // namespace coop::dev::world_kind_probe
