// coop/dev/host_window_mode_judge.cpp -- see coop/dev/host_window_mode_judge.h.

#include "coop/dev/host_window_mode_judge.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <string>

namespace coop::dev::host_window_mode_judge {
namespace {

namespace RV = coop::rig_verdict;
namespace GM = ue_wrap::game_mode;
namespace SB = ue_wrap::save_browser;

bool         g_armed = false;
int          g_mode = -1;
std::wstring g_map;   // the map a Sandbox world was given, empty when the level is not judged
ConcludeFn   g_conclude = nullptr;

// Map and level names compare as the game's FNames do, without case ("Nevada" and "nevada" are one map).
bool SameName(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) {
               return std::towlower(x) == std::towlower(y);
           });
}

void Conclude(RV::Outcome o, const std::string& said) {
    g_armed = false;
    if (g_conclude) g_conclude(o, said.c_str());
}

}  // namespace

void DeleteDrillSlots() {
    const std::wstring name = coop::text::FromUtf8Lossy(kWorldName);
    for (int ord = 0; ord < GM::kCount; ++ord) {
        std::wstring prefix;
        if (!ue_wrap::engine::GetSavePrefix(static_cast<uint8_t>(ord), prefix)) continue;
        const std::wstring slot = prefix + name;
        if (SB::SlotExists(slot) && SB::DeleteSlot(slot))
            UE_LOGI("host-window-mode: deleted the drill's slot '%ls'", slot.c_str());
    }
}

void KeepDrillSlot(int mode) {
    static bool s_said = false;
    std::wstring prefix;
    if (s_said || mode < 0 || !ue_wrap::engine::GetSavePrefix(static_cast<uint8_t>(mode), prefix)) return;
    const std::wstring slot = prefix + coop::text::FromUtf8Lossy(kWorldName);
    if (!SB::SlotExists(slot)) return;
    s_said = true;
    UE_LOGI("host_window_drill: kept slot '%ls' for a join run", slot.c_str());
}

void Arm(int mode, const std::string& map, ConcludeFn conclude) {
    DeleteDrillSlots();
    g_mode = mode;
    g_map = coop::text::FromUtf8Lossy(map.data(), map.size());
    g_conclude = conclude;
    g_armed = true;
    UE_LOGI("host-window-mode: armed -- the new world '%s' is to run under %s%s%s", kWorldName,
            GM::NameOrOrdinal(mode).c_str(), map.empty() ? "" : " on the map ", map.c_str());
}

void OnHosting() {
    if (!g_armed) return;
    const int live = GM::ReadLocal();
    if (live < 0) {
        Conclude(RV::Outcome::Invalid, "the game mode the live world runs under could not be read once the host was up");
        return;
    }
    char said[256];
    if (live != g_mode) {
        std::snprintf(said, sizeof(said), "the world runs under %s (%d), the window was set to %s (%d)",
                      GM::NameOrOrdinal(live).c_str(), live, GM::NameOrOrdinal(g_mode).c_str(), g_mode);
        Conclude(RV::Outcome::Fail, said);
        return;
    }
    if (!g_map.empty()) {
        // The name the engine gives the world of the level that came up, against the map the window gave the save.
        const std::wstring level = ue_wrap::world_identity::CurrentWorldName();
        if (level.empty()) {
            Conclude(RV::Outcome::Invalid, "the name of the loaded level could not be read once the host was up");
            return;
        }
        if (!SameName(level, g_map)) {
            std::snprintf(said, sizeof(said), "the world opened on level '%s', the window gave the new save the map '%s'",
                          coop::text::ToUtf8(level).c_str(), coop::text::ToUtf8(g_map).c_str());
            Conclude(RV::Outcome::Fail, said);
            return;
        }
    }
    std::snprintf(said, sizeof(said), "a new %s world hosted from the window runs under %s%s%s",
                  GM::NameOrOrdinal(live).c_str(), GM::NameOrOrdinal(live).c_str(), g_map.empty() ? "" : ", on the map ",
                  coop::text::ToUtf8(g_map).c_str());
    Conclude(RV::Outcome::Pass, said);
}

}  // namespace coop::dev::host_window_mode_judge
