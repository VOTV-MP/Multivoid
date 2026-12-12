// coop/dev/world_kind_probe.cpp -- see coop/dev/world_kind_probe.h.

#include "coop/dev/world_kind_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <string>

namespace coop::dev::world_kind_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace ws = ue_wrap::world_singleton;
namespace GM = ue_wrap::game_mode;

UE_FACT_FN(kRowBeginPlay, "dev.world_kind_probe", L"mainGamemode_C", L"ReceiveBeginPlay", Declared);
constexpr int kTag = 0x574B5031;  // 'WKP1'

// 0 = not armed, 1 = armed and the watch not settled, 2 = live and the gamemode already up logged, -1 = refused or dead.
int g_state = 0;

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

// An int member of `obj` as its decimal text, or "?" when the class has no such member.
std::string IntMember(void* obj, const wchar_t* member) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), member) : -1;
    return off < 0 ? std::string("?") : std::to_string(*reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(obj) + off));
}

// What the game keeps of its save at this world: the gamemode's flags that its no-save branch and its load set (`editor`,
// `loaded`, `canLoad`, `loadingSublevel`), and the GameInstance's slot name and whether it holds a save object. Reads only.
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
    return std::string("editor=") + BoolMember(gamemode, L"editor") + " loaded=" + IntMember(gamemode, L"loaded") +
           " canLoad=" + BoolMember(gamemode, L"canLoad") + " loadingSublevel=" + BoolMember(gamemode, L"loadingSublevel") +
           " slotName=" + slot + " save_gameInst=" + save;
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
}

// The POST of the gamemode's begin play: the body has run, so isMainMenu and the game mode are as the world will keep them.
void OnBeginPlayPost(const sg::Call& call) { Say(call.object, "after begin play"); }

}  // namespace

void Tick() {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::world_kind_probe);
    if (!s_on) return;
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

}  // namespace coop::dev::world_kind_probe
