// ui/mod_settings/settings_opener.cpp -- see ui/mod_settings/settings_opener.h.

#include "ui/mod_settings/settings_opener.h"

#include "mod_settings_detail.h"

#include "coop/input/game_window_proc.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_screen.h"
#include "ui/settings_door.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/os_cursor.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <cmath>
#include <cstdint>
#include <optional>

namespace ui::mod_settings::settings_opener {
namespace {

namespace U = ue_wrap::umg;
namespace CR = coop::config_registry;
namespace OC = ue_wrap::os_cursor;
namespace NS = ui::native_screen;

constexpr const char* kLog = "settings_opener";

// The request waits for the sections to stand in the screen, and lives only for the press that made it: the press runs the
// observers inside its own call, so the request is answered or dead by the time the press returns. The return waits for the
// screen's Back or the key that leaves it.
const CR::Row*           g_row = nullptr;
settings_door::BackFn    g_back = nullptr;
bool                     g_returning = false;
bool                     g_skipScroll = false;
bool                     g_skipMove = false;
OpenedFn                 g_opened = nullptr;

// Where the OS cursor stood at the player's click on Open Settings (latched in the click's own call).
struct Click {
    bool have = false;
    long x = 0, y = 0;
} g_click;

// What one frame tail reads of the settings view and of the row: the rects (zero for a widget not painted) and how far the view is
// scrolled. Two readings that are equal are a settled one.
struct Reading {
    ue_wrap::FVector2D vtl, vsz, tl, sz;
    float              offset = -1.f;
};

bool SameReading(const Reading& a, const Reading& b) {
    return a.vtl.X == b.vtl.X && a.vtl.Y == b.vtl.Y && a.vsz.X == b.vsz.X && a.vsz.Y == b.vsz.Y && a.tl.X == b.tl.X &&
           a.tl.Y == b.tl.Y && a.sz.X == b.sz.X && a.sz.Y == b.sz.Y && a.offset == b.offset;
}

// The one cursor move of a request, armed when the sections stand and spent by Finish. It exists because the row has no rect until
// Slate has painted it, and a mouse pointed at nothing hovers nothing: the move waits for a settled reading of the row. It is
// bounded in four ways, each a refusal said once: it is the direct effect of the player's own click (armed only by OpenAt's
// request, spent by the first decision, so nothing else ever moves the cursor); the game's window must be in front and the point
// inside its client area; the row's centre must lie inside the visible settings view; and the player's mouse must not have moved
// since the click.
struct PendingMove {
    bool                     armed = false;
    bool                     letGo = false;   // the frame tail on which the request was made is let go: it may precede the paint
    bool                     haveLast = false;
    Reading                  last;            // the previous tail's reading, while haveLast
    ue_wrap::CachedObjRef    slot;
} g_move;

const char* KeyOf(const CR::Row* row) { return row ? row->key : "?"; }

// The open has ended: the one report of the request, to the drill when it listens.
void Finish(Pointing how) {
    g_move.armed = false;
    g_move.haveLast = false;
    g_move.slot.Reset();
    if (g_opened) g_opened(how);
}

// The sections stand in the screen the press showed: the row's area is opened (the player may have folded it on an earlier visit),
// the row is brought into view, and the cursor move is armed for when it has been painted. A press that is not ours (the request
// is empty) drops a return still waiting, since that Settings is the player's own.
void OnBuilt() {
    if (!g_row) {
        if (g_returning) {
            g_returning = false;
            UE_LOGI("%s: Settings was opened by the player's own press: the return is dropped", kLog);
        }
        return;
    }
    const CR::Row* const row = g_row;
    g_row = nullptr;
    void* const scroll = Scroll();
    void* const ctl = Control(row);
    void* const slot = RowWidget(row);
    if (!scroll || !ctl || !slot) {
        UE_LOGW("%s: no scroll box (%p), control (%p) or row slot (%p) for '%s': the row is not shown", kLog, scroll, ctl, slot,
                KeyOf(row));
        Finish(Pointing::NoRow);
        return;
    }
    if (!ExpandAreaOf(row)) UE_LOGW("%s: the area that holds '%s' could not be opened", kLog, KeyOf(row));
    // No animation: the box holds the request until it arranges and then stands at the row, instead of travelling there over the
    // frames that follow. The layout pass works the new sizes out before that arrange.
    if (!g_skipScroll && !U::ScrollWidgetIntoView(scroll, ctl, false, U::ScrollWhere::Center))
        UE_LOGW("%s: the scroll box did not take the request to show '%s'", kLog, KeyOf(row));
    U::ForceLayoutPrepass(scroll);
    // The game's settings controls take no focus (a mouse UI): the row is pointed at as a mouse resting on it would be, by the cursor
    // moving onto it once it is painted and settled (OnFrameTail).
    g_move.slot.Set(slot);
    g_move.letGo = true;
    g_move.haveLast = false;
    g_move.armed = true;
    UE_LOGI("%s: '%s' %s; the cursor goes onto it once it is painted", kLog, KeyOf(row),
            g_skipScroll ? "left where it stands (red arm)" : "scrolled into view");
}

// Decides the armed move on a settled reading of the view and the row. The row's centre is the point.
void Decide(const Reading& r) {
    const ue_wrap::FVector2D& vtl = r.vtl;
    const ue_wrap::FVector2D& vsz = r.vsz;
    const bool painted = r.sz.X > 0.f && r.sz.Y > 0.f;
    const float cx = r.tl.X + r.sz.X * 0.5f;
    const float cy = r.tl.Y + r.sz.Y * 0.5f;
    if (!painted || cx < vtl.X || cx >= vtl.X + vsz.X || cy < vtl.Y || cy >= vtl.Y + vsz.Y) {
        UE_LOGW("%s: the row %s the visible settings view: it is in view at most, and the cursor is left", kLog,
                painted ? "has its centre outside" : "was not painted inside");
        Finish(Pointing::OutOfView);
        return;
    }
    long nowX = 0, nowY = 0;
    if (!g_click.have || !OC::Position(nowX, nowY)) {
        UE_LOGW("%s: the cursor could not be read, so the player's mouse cannot be told from ours: it is left", kLog);
        Finish(Pointing::Refused);
        return;
    }
    if (nowX != g_click.x || nowY != g_click.y) {
        UE_LOGI("%s: the mouse moved since the click (%ld,%ld -> %ld,%ld): the cursor is left to the player", kLog, g_click.x,
                g_click.y, nowX, nowY);
        Finish(Pointing::MouseMoved);
        return;
    }
    if (g_skipMove) {
        UE_LOGW("%s: red arm -- the cursor move is skipped", kLog);
        Finish(Pointing::Rests);
        return;
    }
    // The write goes through the process's SetCursorPos, which the overlay's detour counts among the game's own cursor writes (its
    // diagnostics record this one too; no decision reads them). The game's window is the one the input filter holds.
    switch (OC::MoveTo(coop::input::game_window_proc::Hwnd(), static_cast<long>(std::floor(cx)),
                       static_cast<long>(std::floor(cy)))) {
    case OC::Move::Moved:
        UE_LOGI("%s: the cursor rests on the row at (%.0f,%.0f)", kLog, double(cx), double(cy));
        Finish(Pointing::Rests);
        return;
    case OC::Move::NotForeground:
        UE_LOGW("%s: the game window is not in front: the cursor is left", kLog);
        Finish(Pointing::NotForeground);
        return;
    case OC::Move::OutsideWindow:
        UE_LOGW("%s: the row's centre (%.0f,%.0f) is outside the game window's client area: the cursor is left", kLog, double(cx),
                double(cy));
        Finish(Pointing::OutOfView);
        return;
    case OC::Move::Refused:
        UE_LOGW("%s: the cursor move to (%.0f,%.0f) was not taken", kLog, double(cx), double(cy));
        Finish(Pointing::Refused);
        return;
    }
}

// Whether the menu's page switcher holds a page other than the settings screen the sections stand in. A switcher that cannot be read
// says nothing of the screen, so it is not "another page": the request then waits for the next tail.
bool OnAnotherPage() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const switcher = menu ? NS::DonorField(menu, detail::kMenuSwitcher) : nullptr;
    void* const screen = Screen();
    const std::optional<int32_t> page = switcher ? U::SwitcherIndex(switcher) : std::nullopt;
    return page && screen && *page != U::IndexOfChild(switcher, screen);
}

// The settings screen was left, by its Back or by the key that leaves it: the screen the player came from opens again, by its
// own open (deferred to the next menu tick, which runs after the game has handed the switcher to the menu). Once per request.
void OnLeft() {
    if (g_move.armed) {
        UE_LOGI("%s: Settings was left before the row was painted: the cursor is not moved", kLog);
        Finish(Pointing::Left);
    }
    if (!g_returning) return;
    g_returning = false;
    UE_LOGI("%s: Settings left, back to the screen that sent the player", kLog);
    if (g_back) g_back();
}

bool OpenAt(const CR::Row& row, settings_door::BackFn back) {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) {
        UE_LOGW("%s: refused for '%s': the main menu that holds the pages is %s", kLog, row.key, menu ? "the pause menu" : "not there");
        return false;
    }
    // A request of an earlier click still waiting is the earlier click's: it ends here, and the cursor is read at this click.
    if (g_move.armed) Finish(Pointing::Left);
    g_click.have = OC::Position(g_click.x, g_click.y);
    g_row = &row;
    g_back = back;
    g_returning = back != nullptr;
    if (!ui::mod_settings::PressSettings(menu)) {
        g_row = nullptr;
        g_returning = false;
        UE_LOGW("%s: the menu's Settings button could not be pressed", kLog);
        return false;
    }
    if (g_row) {
        g_row = nullptr;
        g_returning = false;
        UE_LOGW("%s: Settings opened with none of the mod's sections: '%s' is not shown and Back returns to the menu", kLog,
                row.key);
        return false;
    }
    return true;
}

}  // namespace

void Install() {
    OnSectionsBuilt(&OnBuilt);
    OnSettingsLeft(&OnLeft);
    settings_door::Install(&OpenAt);
}

void OnFrameTail() {
    if (!g_move.armed) return;
    // The tail of the click itself is let go: the press ran inside it, so whatever the widgets cache is from before the screen
    // was shown.
    if (g_move.letGo) {
        g_move.letGo = false;
        return;
    }
    // A request outlives the screen it was made for only by a route nobody told: it ends here, said once (Finish spends it).
    if (!Built()) {
        UE_LOGW("%s: the settings sections are gone before the row was painted: the cursor is not moved", kLog);
        Finish(Pointing::Left);
        return;
    }
    if (OnAnotherPage()) {
        UE_LOGW("%s: the settings screen is no longer the page on show: the cursor is not moved", kLog);
        Finish(Pointing::Left);
        return;
    }
    void* const slot = g_move.slot.Get();
    void* const scroll = Scroll();
    if (!slot || !scroll) {
        UE_LOGW("%s: the row or the settings view is gone before the row was painted: the cursor is not moved", kLog);
        Finish(Pointing::Left);
        return;
    }
    // The decision waits for a SETTLED reading: the view and the row's painted rect, and how far the view is scrolled, read the same
    // on two consecutive tails after the click's own. That is a reading that cannot change further (the scroll box has arranged and
    // Slate has painted what it arranged), not a timer: a first reading may still be from before the scroll took effect, or the
    // last visit's geometry of a screen shown again.
    Reading now;
    if (!U::WidgetScreenRect(scroll, now.vtl, now.vsz) || now.vsz.X <= 0.f || now.vsz.Y <= 0.f) {   // the view is not painted yet
        g_move.haveLast = false;
        return;
    }
    if (!U::WidgetScreenRect(slot, now.tl, now.sz) || now.sz.X <= 0.f || now.sz.Y <= 0.f) now.tl = now.sz = ue_wrap::FVector2D{};
    U::ViewOffsetFraction(scroll, now.offset);
    if (!g_move.haveLast || !SameReading(g_move.last, now)) {
        g_move.last = now;
        g_move.haveLast = true;
        return;
    }
    Decide(now);
}

void DevSkipScroll(bool on) { g_skipScroll = on; }
void DevSkipMove(bool on) { g_skipMove = on; }
void DevOnOpened(OpenedFn fn) { g_opened = fn; }

}  // namespace ui::mod_settings::settings_opener
