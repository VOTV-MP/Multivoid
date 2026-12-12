// coop/dev/host_window_mode_judge.cpp -- see coop/dev/host_window_mode_judge.h.

#include "coop/dev/host_window_mode_judge.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/world/game_mode.h"

#include <cstdio>
#include <string>

namespace coop::dev::host_window_mode_judge {
namespace {

namespace RV = coop::rig_verdict;
namespace GM = ue_wrap::game_mode;
namespace SB = ue_wrap::save_browser;

bool       g_armed = false;
int        g_mode = -1;
ConcludeFn g_conclude = nullptr;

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

void Arm(int mode, ConcludeFn conclude) {
    DeleteDrillSlots();
    g_mode = mode;
    g_conclude = conclude;
    g_armed = true;
    UE_LOGI("host-window-mode: armed -- the new world '%s' is to run under %s", kWorldName, GM::NameOrOrdinal(mode).c_str());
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
    std::snprintf(said, sizeof(said), "a new %s world hosted from the window runs under %s", GM::NameOrOrdinal(live).c_str(),
                  GM::NameOrOrdinal(live).c_str());
    Conclude(RV::Outcome::Pass, said);
}

}  // namespace coop::dev::host_window_mode_judge
