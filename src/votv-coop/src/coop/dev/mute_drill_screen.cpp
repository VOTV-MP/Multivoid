// coop/dev/mute_drill_screen.cpp -- the mute drill's screen instruments: the pause menu, its Players page and the
// game's Settings, driven by the player's own events and posted clicks. Each is asked every tick until it answers
// true; a step that changes starts them afresh. See coop/dev/mute_drill.h.

#include "mute_drill_detail.h"

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/dev/host_tools_drill_input.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mute_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace In  = coop::dev::host_tools_drill::input;
namespace M   = ui::pause_players::model;
namespace Dev = ui::pause_players::dev;
namespace MS  = ui::mod_settings;

constexpr uint32_t kStandTicks = 60;   // what a picture shows stands this long before it is shot, and after

struct Screens {
    bool     escSent = false;
    bool     playersPressed = false;
    bool     resumeSent = false;
    bool     backSent = false;
    int      settings = 0;
    uint32_t fill = 0;        // the settings screen's fills before the press
    uint32_t picture = 0;
};
Screens s;

}  // namespace

bool OpenPause() {
    if (ui::pause_menu_state::IsPauseMenuOpen() && ue_wrap::ui_menu::PauseMenu()) return true;
    if (!Dev::WatchesLive()) return false;   // the Players button is injected at the menu's next enterPause
    if (!s.escSent) {
        if (!coop::dev::mod_settings_drill::detail::pause::SendEscape())
            return ScreenInvalid("the Escape event was not found on the local player");
        s.escSent = true;
    }
    return false;
}

void ResetScreens() {
    s = Screens{};
    In::Forget();
    In::Release();
}

bool Press(void* widget, const char* what) {
    const char* invalid = nullptr;
    const bool done = In::Press(widget, what, invalid);
    if (invalid) return ScreenInvalid(std::string(what) + ": " + invalid);
    if (done) In::Forget();
    return done;
}

int RankOfSlot(int slot) {
    for (int r = 0; r < M::Count(); ++r) {
        const M::Entry* const e = M::At(r);
        if (e && !e->synthetic && e->slot == slot) return r;
    }
    return -1;
}

// The screen answered a press before the press was read to its end. What is left of it is dropped, or it would count
// as the next widget's press.
static bool Took() {
    In::Forget();
    return true;
}

bool OpenPlayers() {
    if (ui::pause_menu_state::IsPauseMenuOpen() && Dev::PageShownNow()) return Took();
    if (!OpenPause()) return false;
    if (!s.playersPressed) s.playersPressed = Press(Dev::PlayersButton(), "the Players button");
    return false;
}

bool PickCard(int slot) {
    const int rank = RankOfSlot(slot);
    if (rank < 0) return false;
    const M::Entry* const e = M::At(rank);
    if (M::PickedNo() == e->playerNo) return Took();
    Press(Dev::CardButton(rank), "a player's card");
    return false;
}

bool CloseMenu() {
    if (!ui::pause_menu_state::IsPauseMenuOpen()) {
        s.escSent = s.resumeSent = s.playersPressed = false;
        return true;
    }
    if (!s.resumeSent) {
        void* const menu = ue_wrap::ui_menu::PauseMenu();
        void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"resume") : nullptr;
        if (!fn) return ScreenInvalid("the pause menu's resume was not found");
        const int32_t size = R::FunctionFrameSize(fn);
        std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
        R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
        s.resumeSent = true;
    }
    return false;
}

bool OpenSettings() {
    if (s.settings == 0) {
        const char* dead = "";
        const MS::WatchState watches = MS::Watches(&dead);
        if (watches == MS::WatchState::Dead) return ScreenInvalid(std::string("a dead settings watch: ") + dead);
        if (watches != MS::WatchState::Live || !OpenPause()) return false;
        s.fill = MS::Seen().fill;
        if (!MS::PressSettings(ue_wrap::ui_menu::PauseMenu()))
            return ScreenInvalid("the pause menu's Settings button event was refused");
        s.settings = 1;
        return false;
    }
    if (const char* failure = MS::BuildFailure()) return ScreenInvalid(failure);
    return MS::Built() && MS::Seen().fill != s.fill;
}

bool CloseSettings() {
    if (!s.backSent) {
        MS::DevPressBack();
        s.backSent = true;
        return false;
    }
    if (!CloseMenu()) return false;
    s.backSent = false;
    s.settings = 0;
    return true;
}

bool ReadPlateHead(bool& shown) {
    const int section = MS::SectionOf(coop::config_registry::rows::nameplate.row);
    void* const head = section >= 0 ? MS::SectionHead(static_cast<size_t>(section)) : nullptr;
    const std::optional<uint8_t> vis = head ? ue_wrap::umg::WidgetVisibility(head) : std::nullopt;
    if (!vis) return false;
    shown = *vis != 1;   // ESlateVisibility::Collapsed
    return true;
}

bool Picture(const wchar_t* file) {
    ++s.picture;
    if (s.picture == kStandTicks) {
        const bool ok = harness::screenshot::CaptureNamed(file);
        UE_LOGI("mute_drill: H picture coop-screenshots/%ls %s", file, ok ? "written" : "NOT written");
        if (!ok) return ScreenInvalid("a picture was not written (the line above names it)");
    }
    if (s.picture < 2 * kStandTicks) return false;
    s.picture = 0;
    return true;
}

}  // namespace coop::dev::mute_drill::detail
