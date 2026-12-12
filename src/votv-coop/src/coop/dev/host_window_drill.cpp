// coop/dev/host_window_drill.cpp -- see coop/dev/host_window_drill.h.

#include "coop/dev/host_window_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_window_mode_judge.h"
#include "coop/dev/host_window_rules_judge.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ui/host_session_settings.h"
#include "ui/host_window_native.h"
#include "ui/host_window_newgame.h"
#include "ui/host_window_rules.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/actors/whiteboard.h"      // TextureSize
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/image_header.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/game_rules.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::host_window_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PC = coop::dev::posted_click;
namespace HW = ui::host_window_native;
namespace HS = ui::host_session_settings;
namespace HU = ui::host_window_rules;
namespace RJ = coop::dev::host_window_rules_judge;
namespace MJ = coop::dev::host_window_mode_judge;
namespace HN = ui::host_window_newgame;
namespace GR = ue_wrap::game_rules;
namespace SB = ue_wrap::save_browser;
namespace U  = ue_wrap::umg;

constexpr const char* kTag = "host-window";
// The rules arms judge another thing than the click path, so their line is their own.
constexpr const char* kRulesTag = "host-window-rules";
// ...and the mode arms judge the game mode a new world runs under.
constexpr const char* kModeTag = "host-window-mode";
// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on something that never
// comes ends INVALID and names it. The menu is up and the first save scan in within a boot's worth of ticks.
constexpr uint64_t kBoundMs = 90000;
// The wait for the world to come up from Host is a world load: the host boot's own cap is about two minutes.
constexpr uint64_t kWorldBoundMs = 180000;
// Menu ticks between a screen's state being true and its capture: the capture reads the frame last presented, and Slate paints
// a tick's changes after the tick. A margin for the picture, never a way to reach a milestone.
constexpr int kShotLagTicks = 4;

enum class Arm {
    Off, Green, RedRowShift, RedPreview, RulesExisting, RulesNew, RedRulesWriteOff, RedRulesField, ModeBoot, ModeClick,
    RedModeStory, RedModeMapOff
};

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::host_window_drill);
        if (s == "green") return Arm::Green;
        if (s == "red_row_shift") return Arm::RedRowShift;
        if (s == "red_preview") return Arm::RedPreview;
        if (s == "rules_existing") return Arm::RulesExisting;
        if (s == "rules_new") return Arm::RulesNew;
        if (s == "red_rules_write_off") return Arm::RedRulesWriteOff;
        if (s == "red_rules_field") return Arm::RedRulesField;
        if (s.rfind("mode_boot_", 0) == 0) return Arm::ModeBoot;
        if (s == "mode_click") return Arm::ModeClick;
        if (s == "red_mode_story") return Arm::RedModeStory;
        if (s == "red_mode_map_off") return Arm::RedModeMapOff;
        return Arm::Off;
    }();
    return a;
}

// The rules arms set a world's rules in the window and host it, instead of walking the click path of the others.
bool RulesArm() { return WhichArm() >= Arm::RulesExisting && WhichArm() <= Arm::RedRulesField; }
// ...in a save already on disk (else in a new game).
bool ExistingArm() { return RulesArm() && WhichArm() != Arm::RulesNew; }
// The mode arms host a new world in a game mode, set by the arm's own name or by a click on a pill.
bool ModeArm() { return WhichArm() >= Arm::ModeBoot; }
const char* Tag() { return RulesArm() ? kRulesTag : ModeArm() ? kModeTag : kTag; }
// `mode_boot_<n>`: the ordinal n, which the window is set to without a click.
int BootOrdinal() {
    static const int n = std::atoi(coop::config::ResolveEnum(::coop::config_registry::rows::host_window_drill).c_str() + 10);
    return n;
}

// What is pressed, in order.
enum class Press { Row, Backup, Next, StepBack, HostBack, RulesTab, RuleBool, RuleDifficulty, ConnDirect, Hidden, Host, Pill };

enum class Step {
    WaitReady, WaitBrowser, OpenHost, WaitHost, PickSave, Scroll, Aim, Down, Held, Up, Settled, WaitPreview, ShotLag,
    WaitStepTwo, WaitClosed, WaitRules, WaitWorld, Done
};

// What follows a capture.
enum class After { OpenHost, Backups, StepBack };

const char* PressName(Press p) {
    switch (p) {
    case Press::Row:      return "the save row that holds a screenshot";
    case Press::Backup:   return "a backup row";
    case Press::Next:     return "Next";
    case Press::StepBack: return "Back on step two";
    case Press::HostBack: return "Back on the hosting window";
    case Press::RulesTab: return "the World rules tab";
    case Press::RuleBool: return "the row of the bool rule";
    case Press::RuleDifficulty: return "the row of the difficulty rule";
    case Press::ConnDirect: return "the Direct connection card";
    case Press::Hidden:   return "the row that hides the session from the server browser";
    case Press::Host:     return "Host on step two";
    case Press::Pill:     return "the pill of a mode the game offers";
    }
    return "?";
}

std::string StepWaits(Step s, Press p) {
    switch (s) {
    case Step::WaitReady:   return "the MULTIPLAYER button to be injected";
    case Step::WaitBrowser: return "the browser to show and lay out";
    case Step::OpenHost:    return "the browser to close for the hosting window";
    case Step::WaitHost:    return "the hosting window to show with the saves listed";
    case Step::PickSave:    return "the save files to be read";
    case Step::Scroll:      return "the chosen save's row to scroll into the list's view";
    case Step::Aim:         return std::string("the posted pointer to be on ") + PressName(p);
    case Step::Down:        return "the button-down message to be posted";
    case Step::Held:        return "the screen to see the posted button down";
    case Step::Up:          return "the button-up message to be posted";
    case Step::Settled:     return std::string("the press on ") + PressName(p) + " to be read";
    case Step::WaitPreview: return "the window to answer its screenshot request";
    case Step::ShotLag:     return "the capture";
    case Step::WaitStepTwo: return "step two to show";
    case Step::WaitClosed:  return "the hosting window to close";
    case Step::WaitRules:   return "the rules of the chosen world to be read";
    case Step::WaitWorld:   return "the host's world to come up (rig: READY hosting)";
    case Step::Done:        return "nothing";
    }
    return "?";
}

// Game thread only: Tick is called from the menu tick.
Step         g_step = Step::WaitReady;
uint64_t     g_stepMs = 0;   // when the current step began
Press        g_press = Press::Row;
PC::Aim      g_aim;
uint32_t     g_clicksBefore = 0;     // the window's clicks read before this press
uint64_t     g_rev0 = 0;             // the save scan's revision when the window was asked for
int          g_emptyTicks = 0;
int          g_shotTicks = 0;
const wchar_t* g_shotName = L"";
After        g_after = After::OpenHost;
// The save the drill picked: the first row whose file stores a screenshot, and the pixel size that screenshot's own header
// names, which the window's preview image must come to hold.
int          g_rowIdx = -1;
std::wstring g_rowSlot;
int32_t      g_wantW = 0, g_wantH = 0;
bool         g_scrollAsked = false;  // the list was scrolled toward the picked row
int          g_settleTicks = 0;      // ticks the row's rect has stayed the same inside the view
float        g_settleTop = -1.f, g_settleBottom = -1.f;
std::wstring g_backupSlot;           // the backup row the drill pressed
int          g_backupIdx = -1;
int          g_nextPresses = 0;
bool         g_browserShown = false;
// The rules arms: what the clicks changed, handed to the judge at step two.
RJ::Run      g_run;
std::string  g_boolKey;
bool         g_boolWas = false;
int          g_diffWas = -1;
int          g_modeWant = -1;        // the mode arms: the ordinal the window is set to, and the world must run under
std::string  g_modeMap;              // ...and, for Sandbox, the map the window is set to, which the level must be

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict. A rules arm that had armed its judge puts
// the save back first, whatever the verdict, so no way out leaves the rig's save changed.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    std::string refused;
    if (!RJ::RestoreIfArmed(refused)) o = RV::Outcome::Invalid;   // a save left changed is never a PASS
    if (ModeArm()) MJ::DeleteDrillSlots();                          // the new world's slot goes at every exit
    RV::Say(Tag(), o, "%s%s", what, refused.c_str());
    Go(Step::Done);
}

// A step that waits on something that never comes ends INVALID and names it, once its own bound has passed.
bool PastBound() { return ::GetTickCount64() - g_stepMs > (g_step == Step::WaitWorld ? kWorldBoundMs : kBoundMs); }
void TimeOut() {
    char said[200];
    std::snprintf(said, sizeof(said), "timed out waiting for %s (step %d)", StepWaits(g_step, g_press).c_str(),
                  static_cast<int>(g_step));
    Finish(RV::Outcome::Invalid, said);
}

// A press at a row of a list: the row may sit below the list's view, so it is scrolled in first.
bool NeedsScroll(Press p) { return p == Press::Row || p == Press::RuleBool || p == Press::RuleDifficulty; }

void BeginPress(Press p) {
    g_press = p;
    PC::Forget(g_aim);
    g_scrollAsked = false;
    g_settleTicks = 0;
    g_settleTop = g_settleBottom = -1.f;
    Go(NeedsScroll(p) ? Step::Scroll : Step::Aim);
}
void BeginShot(const wchar_t* name, After then) {
    g_shotName = name;
    g_after = then;
    g_shotTicks = 0;
    Go(Step::ShotLag);
}

// The widget the press aims at, or null when it does not exist yet.
void* TargetOf(Press p) {
    switch (p) {
    case Press::Row:      return HW::SaveRowWidget(g_rowIdx);
    case Press::Backup: {
        void* box = nullptr;
        std::wstring slot;
        bool isMain = false;
        return HW::BackupRow(g_backupIdx, box, slot, isMain) ? box : nullptr;
    }
    case Press::Next:     return HW::NextButton();
    case Press::StepBack: return HS::BackButton();
    case Press::HostBack: return HW::BackButton();
    case Press::RulesTab: return HU::TabBox(1);
    case Press::RuleBool:
    case Press::RuleDifficulty: {
        void* box = nullptr;
        return HU::RuleRow(p == Press::RuleBool ? g_boolKey : std::string("difficulty"), box) ? box : nullptr;
    }
    case Press::ConnDirect: return HW::ConnRowWidget(1);
    case Press::Hidden:   return HS::HiddenRow();
    case Press::Host:     return HS::HostButton();
    case Press::Pill:     return HN::PillBox(g_modeWant);
    }
    return nullptr;
}

PC::Aimed AimAtPress() {
    void* target = TargetOf(g_press);
    if (g_press != Press::Row || WhichArm() != Arm::RedRowShift) return PC::AimAtWidget(g_aim, target);
    // The red arm: one row up from the picked row's middle, which is never the picked save.
    ue_wrap::FVector2D tl{}, sz{};
    if (!target || !U::WidgetScreenRect(target, tl, sz) || sz.X < 1.f || sz.Y < 1.f) return PC::Aimed::Wait;
    return PC::AimAtPoint(g_aim, tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f - sz.Y);
}

bool LaidOut(void* widget) {
    ue_wrap::FVector2D tl{}, sz{};
    return widget && U::WidgetScreenRect(widget, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// The first listed save whose file stores a screenshot, read the way the window reads it: the file's own answer decides what
// the window must show, and the size its header names is what the preview image must come to hold. Each file is read once,
// here, before any click, and the first hit ends the walk (a dev drill: the read is a whole save file per row). -1 when no
// listed save stores one.
int PickSaveWithPreview() {
    for (int i = 0; i < HW::SaveRowCount(); ++i) {
        const std::wstring slot = HW::SaveRowSlot(i);
        std::vector<uint8_t> bytes;
        int32_t w = 0, h = 0;
        if (slot.empty() || !ue_wrap::gvas_meta::ReadSlotPreview(SB::SaveGamesDir() + slot + L".sav", bytes) ||
            !ue_wrap::image_header::PixelSize(bytes.data(), bytes.size(), w, h))
            continue;
        g_rowSlot = slot;
        g_wantW = w;
        g_wantH = h;
        return i;
    }
    return -1;
}

// What the scroll step sees of the row and the list, the four things that say why a row does or does not come into
// view: the list's own offset and its end (the scrollable travel, the box's last arranged extent), the row's rect against
// the list's (the last PAINTED geometry: a row that was never inside the view has none, a zero rect), and whether each
// was laid out at all.
struct ScrollSeen {
    float offset = 0.f, end = 0.f;
    float rowTop = 0.f, rowBottom = 0.f, viewTop = 0.f, viewBottom = 0.f;
    bool  rowLaidOut = false, listLaidOut = false, inView = false;
};

ScrollSeen SeeScroll(void* row, void* list) {
    ScrollSeen s;
    ue_wrap::FVector2D rtl{}, rsz{}, ltl{}, lsz{};
    s.rowLaidOut  = row && U::WidgetScreenRect(row, rtl, rsz) && rsz.Y >= 1.f;
    s.listLaidOut = list && U::WidgetScreenRect(list, ltl, lsz) && lsz.Y >= 1.f;
    if (list) { U::ScrollOffset(list, s.offset); U::ScrollOffsetOfEnd(list, s.end); }
    s.rowTop = rtl.Y; s.rowBottom = rtl.Y + rsz.Y;
    s.viewTop = ltl.Y; s.viewBottom = ltl.Y + lsz.Y;
    s.inView = s.rowLaidOut && s.listLaidOut && s.rowTop >= s.viewTop - 2.f && s.rowBottom <= s.viewBottom + 2.f;
    return s;
}

// One line each time the state of the step changes (the row or the list laid out, the row in view, the first step taken, the
// travel read), not on every step of the scroll, so a run that fails to scroll says why.
void LogScrollChange(const ScrollSeen& s) {
    static long last[2] = {-1, -1};
    const long now[2] = {static_cast<long>(s.end),
                         (s.rowLaidOut ? 1 : 0) | (s.listLaidOut ? 2 : 0) | (g_scrollAsked ? 4 : 0) | (s.inView ? 8 : 0)};
    if (now[0] == last[0] && now[1] == last[1]) return;
    last[0] = now[0];
    last[1] = now[1];
    UE_LOGI("host-window: scroll -- list offset %.1f of %.1f; row y %.0f..%.0f against view y %.0f..%.0f; row laid out=%d "
            "list laid out=%d in view=%d, asked=%d",
            static_cast<double>(s.offset), static_cast<double>(s.end), static_cast<double>(s.rowTop),
            static_cast<double>(s.rowBottom), static_cast<double>(s.viewTop), static_cast<double>(s.viewBottom),
            s.rowLaidOut ? 1 : 0, s.listLaidOut ? 1 : 0, s.inView ? 1 : 0, g_scrollAsked ? 1 : 0);
}

// The first backup row of the chosen save, or -1: the rows are the game's folder order, the main save's own among them.
int FirstBackupRow(std::wstring& slot) {
    for (int i = 0; i < HW::BackupRowCount(); ++i) {
        void* box = nullptr;
        std::wstring s;
        bool isMain = false;
        if (HW::BackupRow(i, box, s, isMain) && !isMain) {
            slot = s;
            return i;
        }
    }
    return -1;
}

void RunAfter() {
    switch (g_after) {
    case After::OpenHost:
        Go(Step::OpenHost);
        return;
    case After::Backups:
        g_backupIdx = FirstBackupRow(g_backupSlot);
        if (g_backupIdx >= 0) {
            UE_LOGI("host-window: the chosen save has backups -- pressing '%ls'", g_backupSlot.c_str());
            BeginPress(Press::Backup);
        } else {
            UE_LOGI("host-window: the chosen save '%ls' has no backup row -- the backup press is not asked of this rig",
                    g_rowSlot.c_str());
            g_nextPresses = 0;
            BeginPress(Press::Next);
        }
        return;
    case After::StepBack:
        BeginPress(Press::StepBack);
        return;
    }
}

// The mode arms start on New game, which is what the window opens on. `mode_boot_<n>` sets the mode without a click, so a
// mode the rig's game keeps locked still proves its boot; the click arms press the first pill the game lets be chosen.
void StartModeArm() {
    HN::SetNameForDrill(MJ::kWorldName);
    if (WhichArm() == Arm::ModeBoot || WhichArm() == Arm::RedModeMapOff) {
        g_modeWant = WhichArm() == Arm::ModeBoot ? BootOrdinal() : ue_wrap::game_mode::kSandbox;
        HN::ChooseForDrill(g_modeWant);
        g_modeMap.clear();
        if (g_modeWant == ue_wrap::game_mode::kSandbox) {
            // The row's index into the game's list (the second map unless set): a world that ignored the choice opens on
            // the default and cannot pass, so the index is not the default's unless the run asks for it.
            const long index = coop::config::ResolveInt(::coop::config_registry::rows::host_window_drill_sandbox_map);
            if (!HN::ChooseMapForDrill(static_cast<int>(index))) {
                char said[160];
                std::snprintf(said, sizeof(said), "the game's sandbox map list has no entry %ld (host_window_drill_sandbox_map)",
                              index);
                Finish(RV::Outcome::Invalid, said);
                return;
            }
            g_modeMap = HN::MapName();
        }
        BeginPress(Press::ConnDirect);
        return;
    }
    if (!HN::FirstClickableNonStory(g_modeWant)) {
        Finish(RV::Outcome::Invalid, "the game offers no mode but Story on this rig, so there is no pill to click");
        return;
    }
    BeginPress(Press::Pill);
}

}  // namespace

bool Disabled(Fix fix) {
    switch (fix) {
    case Fix::PreviewImport: return WhichArm() == Arm::RedPreview;
    case Fix::RulesWrite:    return WhichArm() == Arm::RedRulesWriteOff;
    case Fix::ModeStory:     return WhichArm() == Arm::RedModeStory;
    case Fix::MapWrite:      return WhichArm() == Arm::RedModeMapOff;
    }
    return false;
}

void OnFrameTail() {
    // The wait for the world outlives the menu, whose tick is the drill's other clock: the pump's frame tail runs at the
    // menu and in the world alike, so a host that never reaches `hosting` still ends with a verdict and the save put back.
    if (g_step != Step::WaitWorld || !PastBound()) return;
    TimeOut();
}

void OnMilestone(const char* milestone) {
    if (WhichArm() < Arm::RulesExisting || g_step != Step::WaitWorld || !milestone || std::strcmp(milestone, "hosting") != 0)
        return;
    if (ModeArm()) MJ::OnHosting();
    else RJ::OnHosting();
}

void OnMenuGone() {
    // Before the hold nothing leaks, and the run waits on its own bound; held, no tick will come to give it back.
    if (WhichArm() == Arm::Off || g_step == Step::Done || !ui::native_pointer::Held()) return;
    Finish(RV::Outcome::Invalid,
           (std::string("the menu was destroyed while waiting for ") + StepWaits(g_step, g_press)).c_str());
}

namespace {

// A world loading under a held pointer: the menu is destroyed with no menu tick to say so, and the pointer would stay held
// for the whole game that follows. After the Host press that is the intended result, not a fault.
void OnWorldChange() noexcept {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !ui::native_pointer::Held()) return;
    // Host was pressed and step two read the press: the host's own travel is the result being waited for, and the world
    // that comes up is judged at `hosting`. The pointer goes back now, since no menu tick will come to do it.
    if (g_press == Press::Host && g_step == Step::Settled && HS::HostAttempted()) {
        ui::native_pointer::Release();
        Go(Step::WaitWorld);
        return;
    }
    Finish(RV::Outcome::Invalid, "the world changed while the drill held the pointer");
}

}  // namespace

void Tick(void* menu, bool browserShown) {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !menu) return;
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    g_browserShown = browserShown;

    if (PastBound()) {
        TimeOut();
        return;
    }

    switch (g_step) {
    case Step::WaitReady:
        // The button is part of the way a player opens the browser, so it must exist before the browser opens.
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        UE_LOGI("host-window: arm %d -- opening the browser the way the MULTIPLAYER button does",
                static_cast<int>(WhichArm()));
        ui::server_browser_surface::Open();
        Go(Step::WaitBrowser);
        return;

    case Step::WaitBrowser:
        if (!browserShown || !LaidOut(ui::server_browser_rows::Panel())) return;
        BeginShot(L"host_window_browser.png", After::OpenHost);
        return;

    case Step::OpenHost:
        // As the browser's Host button does it: the browser closes, and the hosting window is asked for. A close that is held
        // (the switcher's index could not be read) is asked again next tick, or the window would record the browser's page.
        if (ui::server_browser_native::CloseNow()) return;
        g_rev0 = SB::Revision();
        HW::Open();
        Go(Step::WaitHost);
        return;

    case Step::WaitHost:
        if (!HW::IsOpen()) return;
        if (WhichArm() == Arm::RulesNew) {
            // New game is what the window opens on: its rules are the ones to set, and no save row is needed.
            BeginPress(Press::RulesTab);
            return;
        }
        if (ModeArm()) {
            StartModeArm();
            return;
        }
        if (HW::SaveRowCount() <= 0) {
            // A scan has landed since the window was asked for and the window has synced it twice over: no save to click.
            if (SB::Revision() > g_rev0 && ++g_emptyTicks > 2)
                Finish(RV::Outcome::Invalid, "the rig has no save on disk, so there is no row to click");
            return;
        }
        Go(Step::PickSave);
        return;

    case Step::PickSave:
        g_rowIdx = PickSaveWithPreview();
        if (g_rowIdx < 0 && RulesArm()) {
            // The rules are judged on the save's file, not on its screenshot: the first listed save will do.
            g_rowIdx = 0;
            g_rowSlot = HW::SaveRowSlot(0);
            UE_LOGI("host-window: no save stores a screenshot -- the rules arm takes the first listed save '%ls'",
                    g_rowSlot.c_str());
        } else if (g_rowIdx < 0) {
            Finish(RV::Outcome::Invalid, "no save on disk stores a screenshot, so the preview cannot be shown or judged");
            return;
        } else {
            UE_LOGI("host-window: picked row %d '%ls' -- the first save that stores a screenshot, %dx%d", g_rowIdx,
                    g_rowSlot.c_str(), static_cast<int>(g_wantW), static_cast<int>(g_wantH));
        }
        BeginPress(Press::Row);
        return;

    case Step::Scroll: {
        // The row may sit below the list's view, where it has never been painted and so has no geometry (a zero rect). The
        // box's own ScrollWidgetIntoView works from the geometry it arranged, as a hand's jump of the scrollbar or the game's
        // own scroll-to does, and holds the request until it can honour it: it is asked once, when the list itself is laid
        // out. The jump leaves the rows that were in view with the rects they last painted, which is the case the list's
        // hit test (native_screen::ChildAtCursor) must answer for: this drill is its red. The press then waits for the row's
        // rect to be inside the view and unchanged for two ticks, so a row still moving is never aimed at.
        // The press's own list: the saves, or the rules of the chosen world.
        void* const row = TargetOf(g_press);
        void* const list = g_press == Press::Row ? HW::SaveListWidget() : HU::ListWidget();
        const ScrollSeen seen = SeeScroll(row, list);
        LogScrollChange(seen);
        if (seen.inView) {
            const bool still = std::fabs(seen.rowTop - g_settleTop) < 0.5f && std::fabs(seen.rowBottom - g_settleBottom) < 0.5f;
            g_settleTop = seen.rowTop;
            g_settleBottom = seen.rowBottom;
            g_settleTicks = still ? g_settleTicks + 1 : 0;
            if (g_settleTicks < 2) return;
            UE_LOGI("host-window: the row settled in view at y %.0f..%.0f (view y %.0f..%.0f), offset %.1f",
                    static_cast<double>(seen.rowTop), static_cast<double>(seen.rowBottom),
                    static_cast<double>(seen.viewTop), static_cast<double>(seen.viewBottom),
                    static_cast<double>(seen.offset));
            PC::Forget(g_aim);
            Go(Step::Aim);
            return;
        }
        g_settleTicks = 0;
        if (g_scrollAsked || !seen.listLaidOut || !row) return;
        if (!U::ScrollWidgetIntoView(list, row, false)) {
            Finish(RV::Outcome::Invalid, "the list could not be asked to scroll the row into view");
            return;
        }
        g_scrollAsked = true;
        return;
    }

    case Step::Aim:
        switch (AimAtPress()) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        g_clicksBefore = HW::ClicksHandled();
        if (!PC::PostDown(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Held);
        return;

    case Step::Held:
        // The release edge is a button seen down on one tick and up on a later one: the up is posted a tick after the
        // screen has read the down.
        if (!ui::native_pointer::LeftDown()) return;
        Go(Step::Up);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Settled);
        return;

    case Step::Settled:
        switch (g_press) {
        case Press::Row:
            // The window's chrome reads the release in a tick of its own: the verdict is of what it did with the click.
            if (HW::ClicksHandled() == g_clicksBefore) return;
            if (HW::SelectedSlot() != g_rowSlot) {
                // Said with the aim and the two slots: which save the click reached, where it was aimed, and for which row.
                char said[320];
                std::snprintf(said, sizeof(said),
                              "a click on the save row (row %d '%s') at client (%ld,%ld) chose %s%s", g_rowIdx,
                              coop::text::ToUtf8(g_rowSlot).c_str(), g_aim.x, g_aim.y,
                              HW::SelectedSlot().empty() ? "no save: the chosen slot is still New game" : "another save: '",
                              HW::SelectedSlot().empty() ? "" : (coop::text::ToUtf8(HW::SelectedSlot()) + "'").c_str());
                Finish(RV::Outcome::Fail, said);
                return;
            }
            if (RulesArm()) {
                // The rules arms go on to the rules of this save; what Next would host is the save itself.
                g_run.slot = HW::TargetSlot();
                UE_LOGI("host-window-rules: the click chose '%ls'", g_run.slot.c_str());
                BeginPress(Press::RulesTab);
                return;
            }
            UE_LOGI("host-window: the click chose '%ls' -- it stores a %dx%d screenshot, the window must show it",
                    g_rowSlot.c_str(), static_cast<int>(g_wantW), static_cast<int>(g_wantH));
            Go(Step::WaitPreview);
            return;

        case Press::Backup:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            if (HW::TargetSlot() != g_backupSlot) {
                Finish(RV::Outcome::Fail, "a click on a backup row did not make that backup what Next hosts");
                return;
            }
            UE_LOGI("host-window: the click on '%ls' made it what Next hosts", g_backupSlot.c_str());
            g_nextPresses = 0;
            BeginPress(Press::Next);
            return;

        case Press::Next:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            // A save of another game version stops the first Next at its warning; the second is "launch anyways".
            if (HW::VersionWarningUp() && g_nextPresses < 1) {
                ++g_nextPresses;
                UE_LOGI("host-window: the chosen save is of another game version -- pressing Next again, as a player does");
                BeginPress(Press::Next);
                return;
            }
            Go(Step::WaitStepTwo);
            return;

        case Press::StepBack:
            // Back on step two hands the switcher to the hosting window.
            if (HS::IsOpen() || !HW::IsOpen()) return;
            BeginPress(Press::HostBack);
            return;

        case Press::HostBack:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            Go(Step::WaitClosed);
            return;

        case Press::RulesTab:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            if (!HU::Shown()) {
                Finish(RV::Outcome::Fail, "a click on the World rules tab did not show the rules");
                return;
            }
            Go(Step::WaitRules);
            return;

        case Press::RuleBool:
        case Press::RuleDifficulty: {
            if (HW::ClicksHandled() == g_clicksBefore) return;
            const bool isBool = g_press == Press::RuleBool;
            GR::RuleField now;
            if (!HU::RuleNow(isBool ? g_boolKey : std::string("difficulty"), now)) {
                Finish(RV::Outcome::Invalid, "the rule just pressed is not in the rules being edited");
                return;
            }
            if (isBool ? now.bval == g_boolWas : now.ival == g_diffWas) {
                Finish(RV::Outcome::Fail, isBool ? "a click on the bool rule's row did not change the rule"
                                                 : "a click on the difficulty row did not change the rule");
                return;
            }
            if (isBool) {
                g_run.boolSet = now.bval;
                if (ExistingArm()) { BeginPress(Press::RuleDifficulty); return; }
            } else {
                g_run.diffSet = now.ival;
            }
            UE_LOGI("host-window-rules: '%s' is %d, set from the window", isBool ? g_boolKey.c_str() : "difficulty",
                    isBool ? (now.bval ? 1 : 0) : now.ival);
            BeginPress(Press::ConnDirect);
            return;
        }

        case Press::Pill:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            if (HN::Mode() != g_modeWant) {
                Finish(RV::Outcome::Fail, "a click on the pill of a mode the game offers did not choose that mode");
                return;
            }
            UE_LOGI("host-window-mode: the click chose %s (%d)", ue_wrap::game_mode::NameOrOrdinal(g_modeWant).c_str(), g_modeWant);
            BeginPress(Press::ConnDirect);
            return;

        case Press::ConnDirect:
            if (HW::ClicksHandled() == g_clicksBefore) return;
            g_nextPresses = 0;
            BeginPress(Press::Next);
            return;

        case Press::Hidden:
            // Step two has no click count: the choice itself is what it did with the press.
            if (!HS::Hidden()) return;
            BeginPress(Press::Host);
            return;

        case Press::Host:
            if (!HS::HostAttempted()) return;
            // The click is read and the host is under way: the screen goes with the world's travel, and the world side
            // (the judge) takes over at rig: READY hosting. The pointer goes back to the OS now, since no tick may be left
            // to do it.
            ui::native_pointer::Release();
            Go(Step::WaitWorld);
            return;
        }
        return;

    case Step::WaitRules: {
        // The tab was pressed; the rules of the chosen world are read on the window's own tick.
        if (HU::Unreadable()) {
            Finish(RV::Outcome::Invalid, "the rules of the chosen world could not be read");
            return;
        }
        if (!HU::Loaded()) return;
        GR::RuleField f;
        if (!HU::FirstEditableBool(g_boolKey) || !HU::RuleNow(g_boolKey, f)) {
            Finish(RV::Outcome::Invalid, "no bool rule is listed that a click can change");
            return;
        }
        g_boolWas = f.bval;
        g_run.boolKey = g_boolKey;
        if (ExistingArm()) {
            void* diffRow = nullptr;
            if (!HU::RuleRow("difficulty", diffRow) || !HU::RuleNow("difficulty", f)) {
                Finish(RV::Outcome::Invalid, "the 'difficulty' rule is not listed as one a click can change");
                return;
            }
            g_diffWas = f.ival;
        }
        UE_LOGI("host-window-rules: the rules are read -- pressing '%s' (now %d)%s", g_boolKey.c_str(), g_boolWas ? 1 : 0,
                ExistingArm() ? " and 'difficulty'" : "");
        BeginPress(Press::RuleBool);
        return;
    }

    case Step::WaitWorld: {
        // The menu is still ticking while the host boots: a host that fails comes back to it with the status said.
        const std::string status = coop::session_manager::HostStatus();
        if (status.rfind("Host failed", 0) == 0)
            Finish(RV::Outcome::Invalid, ("the host did not come up: " + status).c_str());
        return;
    }

    case Step::WaitPreview: {
        // The window's own answer to its request, an event of its reader; the bound only turns a request that never comes
        // back into INVALID.
        if (!HW::PreviewSettled()) return;
        void* tex = U::ImageBrushTexture(HW::PreviewImage());
        if (!tex) {
            Finish(RV::Outcome::Fail,
                   "the chosen save stores a screenshot, the window answered its request, and the preview image has no "
                   "texture");
            return;
        }
        int32_t w = 0, h = 0;
        if (!ue_wrap::whiteboard_draw::TextureSize(tex, w, h)) {
            Finish(RV::Outcome::Invalid, "the size of the preview texture could not be read");
            return;
        }
        if (w != g_wantW || h != g_wantH) {
            char said[200];
            std::snprintf(said, sizeof(said), "the preview texture is %dx%d, the screenshot's own header names %dx%d",
                          static_cast<int>(w), static_cast<int>(h), static_cast<int>(g_wantW), static_cast<int>(g_wantH));
            Finish(RV::Outcome::Fail, said);
            return;
        }
        UE_LOGI("host-window: the preview image shows texture %p, %dx%d as the screenshot's header names", tex,
                static_cast<int>(w), static_cast<int>(h));
        BeginShot(L"host_window_host.png", After::Backups);
        return;
    }

    case Step::ShotLag:
        if (++g_shotTicks < kShotLagTicks) return;
        if (!harness::screenshot::CaptureNamed(g_shotName)) {
            Finish(RV::Outcome::Invalid, "the game window could not be captured");
            return;
        }
        UE_LOGI("host-window: captured coop-screenshots/%ls", g_shotName);
        RunAfter();
        return;

    case Step::WaitStepTwo:
        if (!HS::IsOpen() || !LaidOut(HS::BackButton())) return;
        if (RulesArm()) {
            // Step two is where Host is pressed, on DIRECT and hidden so nothing leaves the machine. Before it, the judge
            // keeps what it compares the rewritten file and the live rules against.
            if (HS::ConnMode() != 1) {
                Finish(RV::Outcome::Fail, "a click on the Direct card did not make Direct the connection step two was given");
                return;
            }
            g_run.existing = ExistingArm();
            g_run.redField = WhichArm() == Arm::RedRulesField;
            std::string why;
            if (!RJ::Arm(g_run, &Finish, why)) {
                Finish(RV::Outcome::Invalid, why.c_str());
                return;
            }
            BeginPress(Press::Hidden);
            return;
        }
        if (ModeArm()) {
            if (HS::ConnMode() != 1) {
                Finish(RV::Outcome::Fail, "a click on the Direct card did not make Direct the connection step two was given");
                return;
            }
            MJ::Arm(g_modeWant, g_modeMap, &Finish);
            BeginPress(Press::Hidden);
            return;
        }
        BeginShot(L"host_window_session.png", After::StepBack);
        return;

    case Step::WaitClosed:
        // Back returns to the page the window was opened from. The window was asked for after the browser closed, so that
        // page is the main menu, and the browser's state is reported, not judged.
        if (HW::IsOpen() || HS::IsOpen()) return;
        {
            const std::string said = std::string("the first save row chosen, its preview checked, ") +
                                     (g_backupIdx >= 0 ? "a backup chosen, " : "no backup row to press, ") +
                                     "Next and both Backs pressed; the window closed (browser shown=" +
                                     (g_browserShown ? "1" : "0") + ")";
            Finish(RV::Outcome::Pass, said.c_str());
        }
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::host_window_drill
