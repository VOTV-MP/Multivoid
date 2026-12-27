// coop/dev/picture_drill_clear.cpp -- the cached arm's last step, on the client that came back: it opens the pause menu, presses
// its Settings button, presses the row's own [Clear...] in the mod's Custom content section and confirms, all with posted clicks.
// PASS once the store and its folder hold no file. FAIL where the press opens no dialog, the dialog offers no Clear, it stays
// open, or a file stands after the store ran it; a bound only says INVALID. Needs drill_cursor on. The posted press here is the
// remember arm's too. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "mod_settings_drill_detail.h"   // pause::SendEscape, scroll::ToTop

#include "coop/config/config_registry.h"
#include "coop/content_store/content_store.h"
#include "coop/dev/posted_click.h"
#include "coop/mod_data/data_place.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ui/join_cover.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_dialog.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <system_error>

namespace coop::dev::picture_drill::detail {
namespace {

namespace CR  = coop::config_registry;
namespace CS  = coop::content_store;
namespace MS  = ui::mod_settings;
namespace ND  = ui::native_dialog;
namespace PC  = coop::dev::posted_click;
namespace PS  = coop::dev::mod_settings_drill::detail::pause;
namespace SC  = coop::dev::mod_settings_drill::detail::scroll;
using Pace = coop::dev::mod_settings_drill::detail::Pace;

PC::Aim g_aim;
int     g_phase = 0;   // a press's own phases

constexpr const char* kDialog = "content_clear";   // the dialog's tag and the row's identifier

enum class At { Escape, Menu, Settings, Sections, Scroll, Clear, Dialog, Confirm, Empty };

At       g_at = At::Escape;
uint64_t g_atMs = 0;
bool     g_scrolled = false;   // the scroll was asked for
size_t   g_kept = 0;           // the files the store held at the press
uint32_t g_revision = 0;       // the store's revision at the confirm

const char* Waits(At at) {
    switch (at) {
    case At::Escape:   return "the settings screen's watches to be live and the join's cover to be gone";
    case At::Menu:     return "the pause menu to open";
    case At::Settings: return "the press of the pause menu's Settings button";
    case At::Sections: return "the settings screen to stand with the mod's sections";
    case At::Scroll:   return "the Clear the content cache row to settle in view";
    case At::Clear:    return "the press of the row's Clear";
    case At::Dialog:   return "the Clear dialog to be up and to take a click";
    case At::Confirm:  return "the press of the dialog's Clear";
    case At::Empty:    return "the store to be empty";
    }
    return "?";
}

void Step(At at) {
    g_at = at;
    g_atMs = Now();
    PressBegin();
}

// The files under the store's folder, temporaries too; false when the folder cannot be listed.
bool FilesOnDisk(size_t& count) {
    namespace fs = std::filesystem;
    count = 0;
    const fs::path folder = fs::path(coop::data_place::DownloadedDir()) / L"content";
    std::error_code ec;
    if (!fs::exists(folder, ec)) return !ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec)) ++count;
    return !ec;
}

void JudgeEmpty() {
    const uint32_t revision = CS::Revision();   // before the counts: a moved revision means they are of after the Clear
    const CS::Now now = CS::Current();
    if (now.files != 0 || now.writes != 0) {
        if (revision != g_revision && now.writes == 0)
            Fail("the store ran the Clear and still holds %zu of %zu files", now.files, g_kept);
        return;
    }
    size_t onDisk = 0;
    if (!FilesOnDisk(onDisk)) return Invalid("the store's folder could not be listed");
    if (onDisk != 0) return Fail("the store holds no file after Clear and %zu stand in its folder", onDisk);
    Fact("Settings' Clear took the %zu kept files: the store and its folder are empty", g_kept);
    Pass("back on the server: what was asked and held is as the arm says, every copy shows its picture, and Settings' Clear "
         "left the store and its folder empty");
}

}  // namespace

void PressBegin() {
    g_phase = 0;
    PC::Forget(g_aim);
}

// True once the click on `widget` has been handled to its end; a press that cannot be made ends the arm INVALID.
bool Press(void* widget, const char* what) {
    if (!widget && g_phase < 3) return false;
    switch (g_phase) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait: break;
        case PC::Aimed::NoWindow: Invalid("the game window was not found to post to"); break;
        case PC::Aimed::Covered: Invalid("%s: %s", what, PC::kCoveredText); break;
        case PC::Aimed::On: g_phase = 1; break;
        }
        return false;
    case 1:
        switch (PC::PostDown(g_aim, widget)) {
        case PC::Pressed::Sent: g_phase = 2; break;
        case PC::Pressed::Moved: g_phase = 0; break;
        case PC::Pressed::NoWindow: Invalid("the game window was not found to post to"); break;
        }
        return false;
    case 2:
        switch (PC::AwaitPress(g_aim, widget, what)) {
        case PC::Landing::Wait: break;
        case PC::Landing::Lost: g_phase = 0; break;
        case PC::Landing::GaveUp: Invalid("%s: %s", what, PC::kNeverPressedText); break;
        case PC::Landing::Landed:
            if (!PC::PostUp(g_aim)) Invalid("the game window was not found to post to");
            else g_phase = 3;
            break;
        }
        return false;
    default:
        if (!PC::ClickHandled(g_aim)) return false;
        if (const char* lost = PC::LostClick(false)) {
            Invalid("%s: %s", what, lost);
            return false;
        }
        return true;
    }
}

void ClearBegin() { Step(At::Escape); }

void ClearTick() {
    if (Now() - g_atMs > kBoundMs) return Invalid("timed out waiting for %s", Waits(g_at));
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    switch (g_at) {
    case At::Escape: {
        const char* dead = "";
        const MS::WatchState watches = MS::Watches(&dead);
        if (watches == MS::WatchState::Dead) return Invalid("the settings watch on %s is dead", dead);
        // A player cannot open the menu under the cover, which holds the keys and gives the mouse to the game as it goes.
        if (watches != MS::WatchState::Live || !menu || ui::join_cover::Up()) return;
        if (!PS::SendEscape()) return Invalid("the Escape event was not found on the local player");
        return Step(At::Menu);
    }
    case At::Menu:
        if (ui::pause_menu_state::IsPauseMenuOpen()) Step(At::Settings);
        return;
    case At::Settings:
        if (menu && Press(ui::native_screen::DonorField(menu, L"button_Settings"), "the pause menu's Settings button"))
            Step(At::Sections);
        return;
    case At::Sections:
        if (const char* failure = MS::BuildFailure()) return Invalid("the settings sections were not built: %s", failure);
        if (!menu || !MS::Built() || MS::Screen() != ui::native_screen::DonorField(menu, L"umg_settings") || MS::Seen().fill == 0)
            return;
        MS::ShowPage(MS::Page::Ours);   // the row stands on our page
        MS::ExpandAreaOf(CR::rows::content_keep.row);
        g_scrolled = false;
        return Step(At::Scroll);
    case At::Scroll: {
        void* const row = MS::NamedRow(kDialog);
        if (!row) return;
        const char* why = "";
        const Pace pace = SC::ToTop(MS::Scroll(), row, g_scrolled, "Clear the content cache", why);
        if (pace == Pace::Invalid) return Invalid("%s", why);
        if (pace == Pace::Done) {
            g_kept = CS::Current().files;
            if (g_kept == 0) return Invalid("the store holds no file before the Clear: nothing is tested");
            Step(At::Clear);
        }
        return;
    }
    case At::Clear:
        if (!Press(MS::NamedControl(kDialog), "the row's Clear")) return;
        if (!ND::IsOpen(kDialog)) return Fail("the press of the row's Clear opened no dialog");
        return Step(At::Dialog);
    case At::Dialog:
        if (!ND::IsShown() || !ND::TakesClicks()) return;
        // The lone OK of a dialog with nothing to clear answers for both roles.
        if (ND::ButtonWidget(ND::Role::Back) == ND::ButtonWidget(ND::Role::Confirm))
            return Fail("the Clear dialog offers no Clear though %zu files are kept", g_kept);
        g_revision = CS::Revision();
        return Step(At::Confirm);
    case At::Confirm:
        if (!Press(ND::ButtonWidget(ND::Role::Confirm), "the dialog's Clear")) return;
        if (ND::IsOpen(kDialog)) return Fail("a click on the dialog's Clear left the dialog open");
        return Step(At::Empty);
    case At::Empty:
        return JudgeEmpty();
    }
}

void ClearEnd() {
    if (g_atMs != 0) ui::native_pointer::Release();
}

}  // namespace coop::dev::picture_drill::detail
