// coop/dev/own_skin_drill_lists.cpp -- the own skin drill's list arms (coop/dev/own_skin_drill.h), the host alone: files,
// what the Profile list shows of the folder's files, and menu, the same list and its pictures at the main menu. The
// screen is opened as its button does and the list's rows are clicked as a player clicks them.

#include "own_skin_drill_detail.h"
#include "drill_creature_stage.h"       // frames waited, the host stood ready (src-local)
#include "drill_turns.h"                // the verdict (src-local)
#include "mod_settings_drill_detail.h"  // the player's Escape and the game's resume (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/posted_click.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_maker.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/pause_menu_state.h"
#include "ui/skin_thumbs.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace coop::dev::own_skin_drill {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace FS  = coop::file_skins;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace MK  = coop::skin_file::maker;
namespace MS  = ui::mod_settings;
namespace PC  = coop::dev::posted_click;
namespace PM  = coop::dev::mod_settings_drill::detail::pause;
namespace ST  = coop::dev::drill_stage;
namespace TH  = ui::skin_thumbs;
namespace TU  = coop::dev::drill_turns;
namespace U   = ue_wrap::umg;

constexpr const char* kRefused[] = {"c_empty", "d_large", "e_broken"};  // the files arm's bad ones
constexpr float kBareMinPx = 16.f;  // the least room left of the skin list for a press beside it

const CR::Row* SkinRow() { return CR::rows::player_skin.row; }

bool Frames(int n) {
    if (ST::Frames(n)) return true;
    TU::Invalid("no frames were presented (is the window covered?)");
    return false;
}

void* PauseMenu() { return ue_wrap::ui_menu::PauseMenu(); }
void* MainMenu() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    return menu && !ue_wrap::ui_menu::IsPauseInstance(menu) ? menu : nullptr;
}

// The player's click on what `target` answers (asked on the game thread), posted one step a presented frame.
bool Click(const std::function<void*()>& target, const char* what) {
    PC::Aim aim;
    bool down = false;
    for (int i = 0; i < 900; ++i) {  // the bound only says INVALID
        bool done = false;
        const char* why = nullptr;
        TU::OnGT([&] {
            void* const w = target();
            if (!w) return;
            if (!down) {
                const PC::Aimed aimed = PC::AimAtWidget(aim, w);
                if (aimed == PC::Aimed::NoWindow) why = "the game window was not found";
                else if (aimed == PC::Aimed::Covered) why = PC::kCoveredText;
                else if (aimed == PC::Aimed::On) down = PC::PostDown(aim, w) == PC::Pressed::Sent;
                return;
            }
            const PC::Landing landing = PC::AwaitPress(aim, w, what);
            if (landing == PC::Landing::Lost) down = false;
            else if (landing == PC::Landing::GaveUp) why = PC::kNeverPressedText;
            else if (landing == PC::Landing::Landed) done = PC::PostUp(aim);
        });
        if (why) {
            TU::Invalid("%hs: %hs", what, why);
            return false;
        }
        if (done) return true;
        if (!Frames(1)) return false;
    }
    TU::Invalid("%hs could not be pressed", what);
    return false;
}

bool ListShut() {
    if (TU::Poll("the skin list to close", 30, [] { return !MS::SkinListOpen(SkinRow()); })) return true;
    TU::Invalid("the skin list did not close");
    return false;
}

// A point of the settings window that the open skin list leaves bare. The list stands from its row's button rightwards,
// so it is midway between the left edge of the window's own list and that button, at the button's height. False when the
// two cannot be read or leave no such ground. Game thread.
bool BesideList(float& x, float& y) {
    ue_wrap::FVector2D page{}, pageSize{}, button{}, buttonSize{};
    if (!U::WidgetScreenRect(MS::Scroll(), page, pageSize) ||
        !U::WidgetScreenRect(MS::Control(SkinRow()), button, buttonSize))
        return false;
    x = (page.X + button.X) * 0.5f;
    y = button.Y + buttonSize.Y * 0.5f;
    return button.X - page.X >= kBareMinPx;
}

// The player's click beside the open list, in the game's window, which closes it with nothing picked.
bool CloseList() {
    PC::Aim aim;
    for (int i = 0; i < 600; ++i) {
        bool done = false, bare = false;
        TU::OnGT([&] {
            float x = 0.f, y = 0.f;
            bare = BesideList(x, y);
            if (bare && PC::AimAtPoint(aim, x, y) == PC::Aimed::On && PC::PostDown(aim, nullptr) == PC::Pressed::Sent)
                done = PC::PostUp(aim);
        });
        if (!bare) {
            TU::Invalid("no bare ground of the settings window left of the skin list");
            return false;
        }
        if (done) return Frames(2) && ListShut();
        if (!Frames(1)) return false;
    }
    TU::Invalid("the place beside the list could not be pressed");
    return false;
}

// The menu's Settings button, our page and its Profile area.
bool OpenSettings(void* (*menuOf)()) {
    bool pressed = false;
    if (TU::Poll("the settings screen's watches", 60, [] {
            const char* dead = nullptr;
            return MS::Watches(&dead) == MS::WatchState::Live;
        }))
        TU::OnGT([&] {
            void* const menu = menuOf();
            pressed = menu && MS::PressSettings(menu);
        });
    if (!pressed || !TU::Poll("the mod's sections", 60, [] { return MS::Built(); })) {
        TU::Invalid("the settings screen did not open with the mod's sections");
        return false;
    }
    TU::OnGT([] {
        MS::ShowPage(MS::Page::Ours);
        if (!MS::ProfileAreaExpanded()) MS::ExpandAreaOf(SkinRow());
    });
    if (!TU::Poll("the Profile section", 60, [] { return MS::ProfileShown(); })) {
        TU::Invalid("the Profile section did not come on screen");
        return false;
    }
    return Frames(5);
}

bool CloseSettings() {
    TU::OnGT([] { MS::DevPressBack(); });
    if (TU::Poll("the settings screen to close", 60, [] { return !MS::ProfileShown(); })) return Frames(5);
    TU::Invalid("the settings screen did not close");
    return false;
}

bool OpenList() {
    TU::OnGT([] { U::ScrollWidgetIntoView(MS::Scroll(), MS::Control(SkinRow())); });
    if (!Frames(5) || !Click([] { return MS::Control(SkinRow()); }, "the skin row's button")) return false;
    if (!TU::Poll("the skin list", 30, [] { return MS::SkinListOpen(SkinRow()); })) {
        TU::Invalid("the skin list did not open");
        return false;
    }
    return Frames(5);
}

struct Line {
    std::wstring label;
    std::string name;  // empty for a heading and a disabled row
};

std::vector<Line> Lines() {
    std::vector<Line> lines;
    TU::OnGT([&] {
        Line line;
        for (size_t i = 0; MS::SkinListLine(SkinRow(), i, line.label, line.name); ++i) lines.push_back(line);
    });
    return lines;
}

// A line that is no skin and holds `words`.
bool Noted(const std::vector<Line>& lines, const std::wstring& words) {
    for (const Line& l : lines)
        if (l.name.empty() && l.label.find(words) != std::wstring::npos) return true;
    return false;
}

bool Lists(const std::vector<Line>& lines, const std::string& name) {
    for (const Line& l : lines)
        if (l.name == name) return true;
    return false;
}

std::wstring WideLeaf(const std::string& as) {
    const std::string leaf = Leaf(as);
    return std::wstring(leaf.begin(), leaf.end());  // the drill's names are ASCII
}

// ---- files ----

bool Library(const std::string& name) {
    TU::StepIs("library");
    const std::vector<LIB::Entry> entries = LIB::Entries();
    int same = 0;
    bool second = false;
    for (const LIB::Entry& e : entries) {
        if (e.name == name) ++same;
        if (e.file == Leaf("b_same")) second = true;
    }
    if (same != 1 || second) {
        TU::Fail("one content in two files stands as %d entries, the second file's %d", same, second ? 1 : 0);
        return false;
    }
    for (const char* const bad : kRefused) {
        bool refused = false;
        for (const LIB::Entry& e : entries)
            if (e.file == Leaf(bad)) refused = e.state == LIB::State::Refused;
        if (!refused) {
            TU::Fail("%hs is not listed as refused", bad);
            return false;
        }
    }
    if (!LIB::More()) {
        TU::Fail("more than 200 files and none is said to be left out");
        return false;
    }
    TU::StepPassed();
    return true;
}

bool Files() {
    std::string name;
    TU::StepIs("stage");
    if (!PutFolder("files")) {
        TU::Invalid("own_skin_dir/files gave no file");
        return false;
    }
    if (!Listed("a_normal", name) || !Library(name)) return false;

    TU::StepIs("worn");
    TU::OnGT([&] {
        LB::RequestBackupSkin(kBackup);  // what the body moves to when the file is gone
        LB::RequestSkin(name);
    });
    if (!WaitWorn(name)) return false;
    TU::StepPassed();

    TU::StepIs("list");
    bool sent = false;
    TU::OnGT([&] { sent = PM::SendEscape(); });
    if (!sent || !TU::Poll("the pause menu", 60, [] { return ui::pause_menu_state::IsPauseMenuOpen() && PauseMenu(); })) {
        TU::Invalid("the pause menu did not open");
        return false;
    }
    if (!OpenSettings(&PauseMenu) || !OpenList()) return false;
    std::vector<Line> lines = Lines();
    for (const char* const bad : kRefused)
        if (!Noted(lines, WideLeaf(bad))) {
            TU::Fail("the list has no row that says %hs cannot be used", bad);
            return false;
        }
    if (!Noted(lines, L"200")) {
        TU::Fail("the list does not say that only the first 200 files are shown");
        return false;
    }
    if (!Lists(lines, name)) {
        TU::Fail("the list does not offer the good file");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("deleted");
    Delete("a_normal");
    Delete("b_same");
    // A list's rows stand as the folder was last read, and opening one reads it again: the next one opened is judged.
    if (!CloseList() || !OpenList()) return false;
    UE_LOGI("own_skin_drill: the first list opened after the delete %hs the deleted skin", Lists(Lines(), name) ? "still lists" : "drops");
    if (!TU::Poll("the folder to be read again", 120, [] { return AllRead(); })) {
        TU::Invalid("the skin folder was never read again");
        return false;
    }
    if (!CloseList() || !OpenList()) return false;
    if (Lists(Lines(), name)) {
        TU::Fail("a list opened after the worn file was deleted still lists it");
        return false;
    }
    bool backup = false;
    std::string on;
    TU::OnGT([&] {
        void* const me = MyBody();
        backup = WearsShipped(me, kBackup);
        on = MeshOn(me);
    });
    if (!backup) {
        TU::Fail("the worn file was deleted and the folder read: the body wears %hs, not the backup", on.c_str());
        return false;
    }
    if (CF::ReadPlayerSkin() != name) {
        TU::Fail("the ini no longer holds the pick whose file was deleted");
        return false;
    }
    if (!CloseList() || !CloseSettings()) return false;
    TU::OnGT([] { PM::Resume(); });
    TU::StepPassed();
    return true;
}

// ---- menu ----

// The held skin's picture is being taken and waits; the baker takes `other`'s all the same.
bool Baked(const std::string& held, const std::string& other) {
    for (;;) {
        bool ready = false, blocked = false;
        if (!TU::Poll("the other skin's picture", 300, [&] {
                ready = TH::StateOf(other, TH::Framing::Head) == TH::State::Ready;
                blocked = !ready && TH::StateOf(held, TH::Framing::Head) == TH::State::Baking &&
                          FS::Ask(other).state == FS::Wearable::Yes &&
                          TH::StateOf(other, TH::Framing::Head) == TH::State::Queued;
                return ready || blocked;
            })) {
            TU::Invalid("the other skin's picture was never taken");
            return false;
        }
        if (ready) return true;
        // A baker that passes over takes a made skin at its next tick, one a frame while the screen is up.
        if (!Frames(60)) return false;
        TU::OnGT([&] { blocked = TH::StateOf(other, TH::Framing::Head) == TH::State::Queued; });
        if (blocked) {
            TU::Fail("the baker waits on the skin being made: the next one's picture is not taken");
            return false;
        }
    }
}

// Closing the screen ends the building: the one in hand is finished and no more is begun.
bool ClosedScreenBuildsNothing() {
    TU::StepIs("closed");
    if (!CloseSettings()) return false;
    const int before = Made("");
    int unmade = 0;
    for (int i = 0; i < kLoads; ++i) {
        char as[16];
        std::snprintf(as, sizeof as, "d_load%02d", i);
        if (!Made(NameOf(as))) ++unmade;
    }
    if (!TU::Poll("the maker to finish", 120, [] { return !MK::Busy(); })) {
        TU::Invalid("the maker never finished");
        return false;
    }
    if (!Frames(120)) return false;
    const int more = Made("") - before;
    if (more > 1) {
        TU::Fail("%d skins were built after the screen closed", more);
        return false;
    }
    if (unmade < 2) {
        TU::Invalid("only %d skin(s) were left to build when the screen closed: nothing was measured", unmade);
        return false;
    }
    TU::StepPassed();
    return true;
}

// The open list scrolled so that the heading over `name`, the player's own skins, and its first rows are in view: its
// fourth skin row is brought in.
void ShowYours(const std::vector<Line>& lines, const std::string& name) {
    size_t skins = 0, first = 0;
    for (const Line& l : lines) {
        if (l.name == name) break;
        if (!l.name.empty()) ++skins;
        else if (l.label.find(L".mvskin") == std::wstring::npos) first = skins;
    }
    TU::OnGT([&] { MS::SkinListReveal(SkinRow(), first + 3); });
}

bool MenuList(const std::string& held, const std::string& other) {
    TU::StepIs("list");
    if (!OpenSettings(&MainMenu) || !OpenList()) return false;
    const std::vector<Line> lines = Lines();
    std::string title;
    bool picture = false, headed = false;
    TU::OnGT([&] {
        title = LIB::TitleOf(other);
        picture = TH::TextureFor(other, TH::Framing::Head) != nullptr;
    });
    int headings = 0;
    bool titled = false;
    for (const Line& l : lines) {
        if (l.name.empty() && l.label.find(L".mvskin") == std::wstring::npos) ++headings;
        if (l.name == other) {
            titled = l.label == coop::text::FromUtf8Lossy(title.data(), title.size());
            headed = headings > 0;
        }
    }
    if (headings < 2 || !headed) {
        TU::Fail("the list's groups have no headings (%d seen)", headings);
        return false;
    }
    if (!titled || title.empty()) {
        TU::Fail("the list does not name the file by its title");
        return false;
    }
    if (!Noted(lines, WideLeaf("c_broken"))) {
        TU::Fail("the list has no row for the broken file");
        return false;
    }
    if (!picture) {
        TU::Fail("the file's row has no picture");
        return false;
    }
    if (!Lists(lines, held)) {
        TU::Fail("the list does not offer the skin that is still being made");
        return false;
    }
    ShowYours(lines, other);
    if (!Frames(5) || !Shot("menu")) return false;
    TU::StepPassed();
    return true;
}

// A pick in the open list and Apply: the ini holds it at once, with no world loaded.
bool Apply(const std::string& other) {
    TU::StepIs("apply");
    size_t at = 0;
    bool found = false;
    TU::OnGT([&] {
        for (size_t i = 0; i < MS::SkinListRows(SkinRow()) && !found; ++i)
            if (MS::SkinListName(SkinRow(), i) == other) {
                at = i;
                found = true;
                MS::SkinListReveal(SkinRow(), i);
            }
    });
    if (!found || !Frames(5) || !Click([at] { return MS::SkinListButton(SkinRow(), at); }, "the file's row") || !ListShut()) {
        TU::Invalid("the file's row could not be picked");
        return false;
    }
    std::string staged;
    if (!TU::Poll("the pick to be staged", 30, [&] { return MS::Staged(SkinRow(), staged) && staged == other; })) {
        TU::Invalid("the click staged no pick");
        return false;
    }
    TU::OnGT([] { MS::DevPressApply(); });
    if (!Frames(3)) return false;
    if (CF::ReadPlayerSkin() != other) {
        TU::Fail("the ini does not hold the file at once after Apply");
        return false;
    }
    bool menu = false;
    TU::OnGT([&] { menu = MainMenu() != nullptr; });
    if (!menu) {
        TU::Fail("Apply at the main menu left the main menu");
        return false;
    }
    if (!CloseSettings()) return false;
    TU::StepPassed();
    return true;
}

bool Menu() {
    TU::StepIs("stage");
    if (!TU::Poll("the main menu", 600, [] { return MainMenu() != nullptr; })) {
        TU::Invalid("the main menu never came");
        return false;
    }
    const std::string held = NameOf("a_held");
    std::string other;
    // The folder is read before the settings open: the pictures are then asked for in one go, in the titles' order, and
    // the baker's first file is the held one and its next the judged one, however the worker's checks fall.
    if (held.empty() || !Listed("b_real", other)) {
        TU::Invalid("the drill's files are not there");
        return false;
    }
    bool sorted = false;
    TU::OnGT([&] {
        const std::string first = LIB::TitleOf(held), next = LIB::TitleOf(other), load = LIB::TitleOf(NameOf("d_load00"));
        sorted = !first.empty() && ::_stricmp(first.c_str(), next.c_str()) < 0 && ::_stricmp(next.c_str(), load.c_str()) < 0;
    });
    if (!sorted) {
        TU::Invalid("the drill's titles do not put the held file first and the judged one next");
        return false;
    }
    if (!OpenSettings(&MainMenu)) return false;
    FS::Wearable asked = FS::Wearable::No;
    TU::OnGT([&] { asked = FS::Ask(held).state; });
    if (asked != FS::Wearable::Making) {
        TU::Invalid("own_skin_hold does not hold the drill's first file");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("pictures");
    if (!Baked(held, other)) return false;
    TH::State state = TH::State::Unknown;
    TU::OnGT([&] { state = TH::StateOf(held, TH::Framing::Head); });
    if (state == TH::State::Ready) {
        TU::Invalid("the held skin has a picture: the knob did not hold");
        return false;
    }
    TU::StepPassed();
    return ClosedScreenBuildsNothing() && MenuList(held, other) && Apply(other);
}

}  // namespace

void RunFiles() {
    if (!ST::HostUp()) return;
    const bool passed = Files();
    TU::OnGT([] { PC::Release(); });
    Restore();
    if (passed) TU::PassAll();
}

void RunMenu() {
    const bool passed = Menu();
    TU::OnGT([] { PC::Release(); });
    Restore();
    if (passed) TU::PassAll();
}

}  // namespace coop::dev::own_skin_drill
