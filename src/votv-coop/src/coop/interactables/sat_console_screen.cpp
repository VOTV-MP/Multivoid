// coop/interactables/sat_console_screen.cpp -- see coop/interactables/sat_console_screen.h.

#include "coop/interactables/sat_console_screen.h"

#include "ue_wrap/desk/sat_console.h"

#include <map>
#include <string>
#include <utility>

namespace coop::sat_console_screen {
namespace {

namespace SC = ue_wrap::sat_console;

// EVERY PEER: what each console printed and whether it is busy, as the host tells it, and the console this
// machine's terminal shows: the panel its player last used. The shown console's lines go onto the terminal as
// they come, after whatever it printed itself; moving to another console shows that console's lines.
struct Screen {
    std::wstring log;
    bool busy = false;
};
std::map<std::wstring, Screen> g_screens;
std::wstring g_shown;
void* g_shownPanel = nullptr;  // the panel object g_shown was read from: its name is read again only when it moves
bool g_haveShown = false;
// Whether a line this terminal ran itself holds its busy flag: the shown console's level sets it while that
// console is busy and clears only what it set.
bool g_localHolds = false;


// What `now` printed after `before`: fixLog keeps the last 3000 characters, so `now` is a tail of `before`
// followed by the new lines. False when `now` holds no tail of `before` (a console whose lines were replaced).
bool TailAfter(const std::wstring& before, const std::wstring& now, std::wstring& added) {
    const size_t most = before.size() < now.size() ? before.size() : now.size();
    for (size_t j = most;; --j) {
        if (before.compare(before.size() - j, j, now, 0, j) == 0) {
            added = now.substr(j);
            return j > 0 || before.empty();
        }
        if (j == 0) return false;
    }
}

}  // namespace

bool ShownBusy() {
    auto it = g_screens.find(g_shown);
    return g_haveShown && it != g_screens.end() && it->second.busy;
}

namespace {

void PaintBusy(void* term) {
    const bool busy = ShownBusy();
    if (busy || !g_localHolds) SC::WriteProcessing(term, busy);
}

// The terminal moved to another console: that console's lines, and its level.
void Repaint(void* term) {
    auto it = g_screens.find(g_shown);
    SC::WriteLog(term, it != g_screens.end() ? it->second.log : std::wstring());
    PaintBusy(term);
}

}  // namespace

void FollowShown() {
    void* term = SC::LocalTerminal();
    if (!term) return;
    void* const used = SC::ReadUsed(term);
    if (g_haveShown && used == g_shownPanel) return;  // the per-tick steady state: one pointer read
    g_shownPanel = used;
    const std::wstring panel = SC::PanelName(used);
    if (!g_haveShown) {
        g_haveShown = true;  // first sight: what it shows stays until a console's lines come
        g_shown = panel;
        PaintBusy(term);
        return;
    }
    if (panel == g_shown) return;
    g_shown = panel;
    Repaint(term);
}

void ApplyShow(const std::wstring& panel, const std::wstring& log) {
    Screen& sc = g_screens[panel];
    const std::wstring before = std::move(sc.log);
    sc.log = log;
    void* term = g_haveShown && panel == g_shown ? SC::LocalTerminal() : nullptr;
    if (!term) return;
    std::wstring added, cur;
    if (TailAfter(before, log, added) && SC::ReadLog(term, cur)) SC::WriteLog(term, cur + added);
    else SC::WriteLog(term, log);
}

void ApplyBusy(const std::wstring& panel, bool busy) {
    g_screens[panel].busy = busy;
    if (g_haveShown && panel == g_shown)
        if (void* term = SC::LocalTerminal()) PaintBusy(term);
}

// After this machine's terminal ran a body of its own. While the shown console is busy the flag is that
// console's: a line this terminal ran itself may have cleared it, and it is set again, the line's hold over.
// Else the flag is the line's own.
void AfterLocalBody(void* term) {
    bool busy = false;
    if (!SC::ReadProcessing(term, busy)) return;
    if (ShownBusy()) {
        if (!busy) {
            g_localHolds = false;
            SC::WriteProcessing(term, true);
        }
    } else {
        g_localHolds = busy;
    }
}

// The session's end, in two steps the lane takes at its own places: the flag this terminal holds only as the shown
// console's goes first, and the kept screens and the console shown are forgotten after the terminals are discarded.
void ReleaseLocal() {
    if (ShownBusy() && !g_localHolds)
        if (void* term = SC::LocalTerminal()) SC::WriteProcessing(term, false);
    g_localHolds = false;
}

void Clear() {
    g_screens.clear();
    g_shown.clear();
    g_shownPanel = nullptr;
    g_haveShown = false;
}

}  // namespace coop::sat_console_screen
