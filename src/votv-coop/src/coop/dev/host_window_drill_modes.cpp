// coop/dev/host_window_drill_modes.cpp -- see host_window_drill_modes.h.

#include "host_window_drill_modes.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_window_mode_judge.h"
#include "ui/host_window_newgame.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/game_mode.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::host_window_drill::modes {
namespace {

namespace MJ = coop::dev::host_window_mode_judge;
namespace HN = ui::host_window_newgame;

int         g_modeWant = -1;   // the ordinal the window is set to, and the world must run under
std::string g_modeMap;         // ...and, for Sandbox, the map the window is set to, which the level must be

// The Sandbox map a mode arm asks for when host_window_drill_sandbox_map is unset, found by its name in the game's list at run time.
constexpr const wchar_t* kDrillSandboxMap = L"flatgrass";

// `mode_boot_<n>`: the ordinal n, which the window is set to without a click. -1 when what follows the prefix is not digits
// naming a game mode, which ends the run INVALID (never ordinal 0, which is Story).
int BootOrdinal() {
    static const int n = [] {
        const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::host_window_drill);
        const std::string digits = arm.size() > 10 ? arm.substr(10) : std::string();
        if (digits.empty() || digits.size() > 2 || digits.find_first_not_of("0123456789") != std::string::npos) return -1;
        const int ordinal = std::atoi(digits.c_str());
        return ue_wrap::game_mode::IsValid(ordinal) ? ordinal : -1;
    }();
    return n;
}

}  // namespace

int Want() { return g_modeWant; }
const std::string& Map() { return g_modeMap; }

// The mode arms start on New game, which is what the window opens on. `mode_boot_<n>` sets the mode without a click, so a
// mode the rig's game keeps locked still proves its boot; the click arms press the first pill the game lets be chosen.
Opening Open(Kind kind, std::string& why) {
    HN::SetNameForDrill(MJ::kWorldName);
    if (kind == Kind::Default) {
        g_modeWant = ue_wrap::game_mode::kStory;
        g_modeMap.clear();
        return Opening::ConnDirect;
    }
    if (kind != Kind::Click) {
        g_modeWant = kind == Kind::BootOrdinal ? BootOrdinal() : ue_wrap::game_mode::kSandbox;
        if (g_modeWant < 0) {
            why = "the arm's name 'mode_boot_<n>' carries no game mode ordinal";
            return Opening::Invalid;
        }
        HN::ChooseForDrill(g_modeWant);
        g_modeMap.clear();
        if (g_modeWant == ue_wrap::game_mode::kSandbox) {
            // The row's index into the game's list, or the map named kDrillSandboxMap when it is unset: a world that
            // ignored the choice opens on the list's default and cannot pass, so the map is never the default's unless the
            // run asks for it by index.
            const long index = coop::config::ResolveInt(::coop::config_registry::rows::host_window_drill_sandbox_map);
            if (index < 0 ? !HN::ChooseMapByNameForDrill(kDrillSandboxMap) : !HN::ChooseMapForDrill(static_cast<int>(index))) {
                char said[200];
                if (index < 0)
                    std::snprintf(said, sizeof(said), "the game's sandbox map list has no map named '%ls'", kDrillSandboxMap);
                else
                    std::snprintf(said, sizeof(said),
                                  "the game's sandbox map list has no entry %ld (host_window_drill_sandbox_map)", index);
                why = said;
                return Opening::Invalid;
            }
            g_modeMap = HN::MapName();
        }
        return Opening::ConnDirect;
    }
    if (!HN::FirstClickableNonStory(g_modeWant)) {
        why = "the game offers no mode but Story on this rig, so there is no pill to click";
        return Opening::Invalid;
    }
    return Opening::Pill;
}

bool PillChose() {
    if (HN::Mode() != g_modeWant) return false;
    UE_LOGI("host-window-mode: the click chose %s (%d)", ue_wrap::game_mode::NameOrOrdinal(g_modeWant).c_str(), g_modeWant);
    return true;
}

}  // namespace coop::dev::host_window_drill::modes
