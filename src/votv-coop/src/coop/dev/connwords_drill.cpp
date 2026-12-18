// coop/dev/connwords_drill.cpp -- see coop/dev/connwords_drill.h.

#include "coop/dev/connwords_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/net/lobby_client.h"
#include "coop/net/link_kind.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "l10n/l10n.h"
#include "ui/link_format.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::connwords_drill {
namespace {

namespace RV    = coop::rig_verdict;
namespace Rows  = ui::server_browser_rows;
namespace Pane  = ui::server_browser_panels;
namespace PC    = coop::dev::posted_click;
namespace sm    = coop::session_manager;
namespace calls = ui::mod_settings::calls;
namespace U     = ue_wrap::umg;
using Row = coop::net::lobby::LobbyRow;

constexpr const char* kTag     = "connwords";
constexpr const char* kListTag = "connwords-list";
// Every browser step is bounded by this, counted from the step's own start: a step that waits on something that never
// comes ends INVALID and names it. The menu is up and the master's first list in within a boot's worth of ticks.
constexpr uint64_t kBoundMs = 90000;
// The list arm waits on a second process: the client boots, loads and joins, which takes a run's worth of minutes.
constexpr uint64_t kPeerBoundMs = 300000;
// The host measures a link at about 1 Hz and republishes it with the roster; a client row with no kind after a minute is
// a link nobody measures.
constexpr uint64_t kLinkBoundMs = 60000;

enum class Arm { Off, Green, List, RedPane, RedList };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::connwords_drill);
        if (s == "green") return Arm::Green;
        if (s == "list") return Arm::List;
        if (s == "red_pane") return Arm::RedPane;
        if (s == "red_list") return Arm::RedList;
        return Arm::Off;
    }();
    return a;
}

// One kind of row, and what its cell and its pane must read. The kinds are found by the rows' data, never by index.
struct Kind {
    const char*    name;
    const wchar_t* cell;     // the row's link cell
    const wchar_t* hosted;   // the pane's first line
    const wchar_t* playersIn; // the pane's second line
};
constexpr Kind kKinds[] = {
    {"A (Automatic, nobody in)",  L"",          L"Hosted with: Automatic",  L""},
    {"B (Open port)",             L"Open port", L"Hosted with: Open port",  L""},
    {"C (Automatic, links counted)", L"",       L"Hosted with: Automatic",
     L"Players already in: 2 direct, 1 relayed, 1 on the host's network"},
};
constexpr int kKindCount = static_cast<int>(std::size(kKinds));

enum class Step {
    WaitReady, WaitShown, Find, ReadCell, Scroll, Settle, RowHover, Down, Up, WaitChosen, ReadPane, Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:  return "the MULTIPLAYER button to be injected";
    case Step::WaitShown:  return "the browser to show with the master's list painted";
    case Step::Find:       return "the list to be painted for the row kinds";
    case Step::ReadCell:   return "the row's link cell to be read";
    case Step::Scroll:     return "the list to be asked to scroll the row into view";
    case Step::Settle:     return "the posted pointer to be on the row";
    case Step::RowHover:   return "the list to read the row under the pointer as hovered (Slate raised no hover on the row's button)";
    case Step::Down:       return "the button-down message to be posted";
    case Step::Up:         return "the button-up message to be posted";
    case Step::WaitChosen: return "the press to choose the row";
    case Step::ReadPane:   return "the details pane's lines to be read";
    case Step::Done:       return "nothing";
    }
    return "?";
}

// Game thread only: Tick is called from the menu tick.
Step        g_step = Step::WaitReady;
uint64_t    g_stepMs = 0;                 // when the current step began
int         g_kind = 0;                   // the kind being pressed
std::string g_ids[kKindCount];            // the lobby each kind was found as
std::string g_before;                     // the chosen lobby before the press
PC::Aim     g_aim;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

std::string Narrow(const std::wstring& w) { return calls::Narrow(w); }

// What a widget reads now, through the text block's own GetText. False when the read itself failed.
bool ReadText(void* widget, std::wstring& out) {
    return widget && calls::GetText(widget, L"TextBlock", L"GetText", out);
}

// The shown row that shows `id` now, or -1: the list may have been refreshed since the kind was found.
int IndexOf(const std::string& id) {
    const int n = Rows::ShownRows();
    for (int i = 0; i < n; ++i)
        if (id == Rows::RowId(i)) return i;
    return -1;
}

// 0 = A, 1 = B, 2 = C by the row's data alone: open-port, else counted links, else neither.
int KindOf(const Row& r) {
    if (r.direct) return 1;
    return (r.links.relayed + r.links.direct + r.links.lan) > 0 ? 2 : 0;
}

// A read judged against its literal: false says FAIL naming the kind, the widget, the expected and the read text.
bool Judge(const char* widgetName, const std::wstring& read, const wchar_t* want) {
    if (read == want) return true;
    char what[320];
    std::snprintf(what, sizeof(what), "row %s, %s: expected '%s', read '%s'", kKinds[g_kind].name, widgetName,
                  Narrow(want).c_str(), Narrow(read).c_str());
    Finish(RV::Outcome::Fail, what);
    return false;
}

void ReadyTick(void* menu) {
    // The button is part of the way a player opens the browser, so it must exist before the browser opens.
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
    // The expected strings are literal English. The active locale is empty for English, whether the language row says it or
    // follows the Windows display language.
    if (l10n::ActiveLocale()[0] != '\0') {
        Finish(RV::Outcome::Invalid, (std::string("the interface is not English (locale ") + l10n::ActiveLocale() +
                                      "): the words this drill judges are English").c_str());
        return;
    }
    // A row is a UButton, which hovers and completes a click only while Slate reads the held pointer through the drill's
    // cursor.
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    UE_LOGI("connwords: arm %d -- opening the browser the way the MULTIPLAYER button does", static_cast<int>(WhichArm()));
    ui::server_browser_surface::Open();
    Go(Step::WaitShown);
}

void FindTick() {
    // The list is painted, so a kind with no row is the master's list, not the screen's.
    if (sm::RowsGeneration() != Rows::PaintedGeneration()) return;
    std::vector<Row> raw;
    sm::CopyRows(raw);
    bool found[kKindCount] = {};
    const int shown = Rows::ShownRows();
    for (int i = 0; i < shown; ++i) {
        const std::string id = Rows::RowId(i);
        for (const Row& r : raw) {
            if (r.lobbyId != id) continue;
            const int k = KindOf(r);
            if (!found[k]) {
                found[k] = true;
                g_ids[k] = id;
            }
            break;
        }
    }
    for (int k = 0; k < kKindCount; ++k) {
        if (found[k]) continue;
        Finish(RV::Outcome::Invalid, (std::string("the master does not serve the conn-mix rows: no shown row of kind ") +
                                      kKinds[k].name).c_str());
        return;
    }
    if (Rows::SelectedId()[0] != '\0') {
        Finish(RV::Outcome::Invalid, "a row was already chosen before the first press");
        return;
    }
    UE_LOGI("connwords: rows found -- A %s, B %s, C %s", g_ids[0].c_str(), g_ids[1].c_str(), g_ids[2].c_str());
    g_kind = 0;
    Go(Step::ReadCell);
}

// The three steps that need the row's button: aim at it, wait for the list to read it as hovered, press it.
void PressTick(const std::string& id) {
    void* const button = Rows::Button(IndexOf(id));
    switch (g_step) {
    case Step::Settle:
        // A held pointer needs no foreground window: the posted pointer is read back through the screens' own conversion
        // until it is on the control.
        switch (PC::AimAtWidget(g_aim, button)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On:       Go(Step::RowHover); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        }
        return;

    case Step::RowHover:
        // The row's hover event is what Slate raises when the pointer is on its button inside the list's scroll box: a
        // pointer that is on the row (the aim confirmed it) and raises no hover is a button the scroll box never delivered
        // to, which is no verdict on the click, so this wait ends INVALID at its bound and names it.
        if (Rows::HoveredRow() != IndexOf(id)) return;
        Go(Step::Down);
        return;

    case Step::Down:
        g_before = Rows::SelectedId();
        switch (PC::PostDown(g_aim, button)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Settle); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        // The release is posted on the next tick: the press is the drill's own state, the messages reach the window in order.
        Go(Step::Up);
        return;

    default:
        return;
    }
}

}  // namespace

bool RedPane() {
    return WhichArm() == Arm::RedPane;
}

bool RedList() {
    return WhichArm() == Arm::RedList;
}

void OnMenuGone() {
    const Arm a = WhichArm();
    // Before the hold nothing leaks, and the run waits on its own bound; held, no tick will come to give it back.
    if ((a != Arm::Green && a != Arm::RedPane) || g_step == Step::Done || !ui::native_pointer::Held()) return;
    Finish(RV::Outcome::Invalid, (std::string("the menu was destroyed while waiting for ") + StepWaits(g_step)).c_str());
}

void Tick(void* menu, bool shown) {
    const Arm a = WhichArm();
    if ((a != Arm::Green && a != Arm::RedPane) || g_step == Step::Done || !menu) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();

    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        ui::native_pointer::Release();
        RV::Say(kTag, RV::Outcome::Invalid, "timed out waiting for %s (step %d, kind %s)", StepWaits(g_step),
                static_cast<int>(g_step), kKinds[g_kind].name);
        Go(Step::Done);
        return;
    }

    const std::string& id = g_ids[g_kind];
    switch (g_step) {
    case Step::WaitReady:
        ReadyTick(menu);
        return;

    case Step::WaitShown:
        // The master's list is in once the rows have answered and the painted generation caught up with it.
        if (!shown || !sm::RowsHaveData() || sm::RowsGeneration() != Rows::PaintedGeneration()) return;
        Go(Step::Find);
        return;

    case Step::Find:
        FindTick();
        return;

    case Step::ReadCell: {
        // Read before any click: the cell is the row's own, and a row at rest says it already.
        const int idx = IndexOf(id);
        if (idx < 0) {
            Finish(RV::Outcome::Invalid, (std::string("the row of kind ") + kKinds[g_kind].name + " left the list").c_str());
            return;
        }
        std::wstring text;
        if (!ReadText(Rows::LinkCell(idx), text)) {
            // A cell read as "" may be a failed conversion: a failed read names the widget and is INVALID, never a match.
            Finish(RV::Outcome::Invalid, "the row's link cell could not be read (no GetText, or no cell)");
            return;
        }
        if (!Judge("link cell", text, kKinds[g_kind].cell)) return;
        UE_LOGI("connwords: row %s -- the link cell reads '%s'", kKinds[g_kind].name, Narrow(text).c_str());
        PC::Forget(g_aim);
        Go(Step::Scroll);
        return;
    }

    case Step::Scroll: {
        // The row may sit below the list's view, where it has never been painted and has no geometry: the list's own
        // scroll-to brings it in, and the aim below waits for its rect to hold still.
        const int idx = IndexOf(id);
        if (idx < 0 || !Rows::Button(idx)) {
            Finish(RV::Outcome::Invalid, (std::string("the row of kind ") + kKinds[g_kind].name + " left the list").c_str());
            return;
        }
        if (!U::ScrollWidgetIntoView(Rows::Panel(), Rows::Button(idx), false)) {
            Finish(RV::Outcome::Invalid, "the list could not be asked to scroll the row into view");
            return;
        }
        Go(Step::Settle);
        return;
    }

    case Step::Settle:
    case Step::RowHover:
    case Step::Down:
        // The row may move under a refresh: the lobby the press is judged against is the one the row under the pointer shows.
        if (IndexOf(id) < 0) {
            Finish(RV::Outcome::Invalid, (std::string("the row of kind ") + kKinds[g_kind].name + " left the list").c_str());
            return;
        }
        PressTick(id);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WaitChosen);
        return;

    case Step::WaitChosen: {
        // Slate raises the row's click inside the message that carries the release, and the click's handler repaints the
        // panes in the same call: the effect is judged first, and FAIL is said the moment that message has been handled
        // and the row is not the chosen one (or at once when another row was chosen).
        const std::string chosen = Rows::SelectedId();
        if (chosen == id) {
            Go(Step::ReadPane);
        } else if (chosen != g_before) {
            Finish(RV::Outcome::Fail, (std::string("the press on row ") + kKinds[g_kind].name + " chose another lobby (" +
                                       chosen + ", the row shows " + id + ")").c_str());
        } else if (PC::ClickHandled(g_aim)) {
            Finish(RV::Outcome::Fail,
                   (std::string("a click on row ") + kKinds[g_kind].name + " was handled and it was not chosen").c_str());
        }
        return;
    }

    case Step::ReadPane: {
        std::wstring hosted, in;
        // A line read as "" may be a failed conversion, so a failed read names its widget and is INVALID, never a match.
        if (!ReadText(Pane::HostedLine(), hosted)) {
            Finish(RV::Outcome::Invalid, "the details pane's first line could not be read (no GetText, or no line)");
            return;
        }
        if (!Judge("pane first line", hosted, kKinds[g_kind].hosted)) return;
        // The first line is never empty, so a conversion that works has been shown by the judged read above.
        if (!ReadText(Pane::PlayersInLine(), in)) {
            Finish(RV::Outcome::Invalid, "the details pane's players-already-in line could not be read (no GetText, or no line)");
            return;
        }
        if (!Judge("pane second line", in, kKinds[g_kind].playersIn)) return;
        UE_LOGI("connwords: row %s -- the pane reads '%s' and '%s'", kKinds[g_kind].name, Narrow(hosted).c_str(),
                Narrow(in).c_str());
        if (++g_kind >= kKindCount) {
            Finish(RV::Outcome::Pass, "the cells and the panes of an Automatic game, an open-port game and a counted one");
            return;
        }
        Go(Step::ReadCell);
        return;
    }

    case Step::Done:
        return;
    }
}

namespace {

// The list arm. The host judges; a client runs nothing.
enum class ListStep { Words, WaitPeer, WaitLink, Done };
ListStep           g_listStep = ListStep::Words;
uint64_t           g_listMs = 0;
std::atomic<bool>  g_peerReady{false};

void ListFinish(RV::Outcome o, const char* what) {
    RV::Say(kListTag, o, "%s", what);
    g_listStep = ListStep::Done;
}

void ListGo(ListStep s) {
    g_listStep = s;
    g_listMs = ::GetTickCount64();
}

// The five words the player list can show, each against its literal.
bool JudgeWords() {
    struct W { coop::net::LinkKind kind; const char* want; };
    constexpr W kWords[] = {
        {coop::net::LinkKind::Local,   "n/a"},
        {coop::net::LinkKind::Lan,     "Local network"},
        {coop::net::LinkKind::Direct,  "Direct"},
        {coop::net::LinkKind::Relayed, "Relayed"},
        {coop::net::LinkKind::Unknown, "measuring..."},
    };
    for (const W& w : kWords) {
        const char* got = ui::link_format::LinkLabel(w.kind);
        if (std::strcmp(got, w.want) == 0) continue;
        char what[256];
        std::snprintf(what, sizeof(what), "the player list says '%s' for a %s link, expected '%s'", got,
                      coop::net::LinkKindName(w.kind), w.want);
        ListFinish(RV::Outcome::Fail, what);
        return false;
    }
    return true;
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (WhichArm() == Arm::List && milestone && std::strcmp(milestone, "peer-world-ready") == 0)
        g_peerReady.store(true, std::memory_order_release);
}

void TickList() {
    const Arm arm = WhichArm();
    if ((arm != Arm::List && arm != Arm::RedList) || g_listStep == ListStep::Done) return;
    // The host is the one judge, and only a live session has a host: out of one this is a latched read and a return.
    if (!coop::roster::LocalIsHost()) return;
    if (g_listMs == 0) g_listMs = ::GetTickCount64();
    const uint64_t waited = ::GetTickCount64() - g_listMs;

    switch (g_listStep) {
    case ListStep::Words:
        if (l10n::ActiveLocale()[0] != '\0') {
            ListFinish(RV::Outcome::Invalid, (std::string("the interface is not English (locale ") + l10n::ActiveLocale() +
                                              "): the words this drill judges are English").c_str());
            return;
        }
        if (!JudgeWords()) return;
        UE_LOGI("connwords: the five link words read as designed");
        ListGo(ListStep::WaitPeer);
        return;

    case ListStep::WaitPeer:
        if (g_peerReady.load(std::memory_order_acquire)) {
            ListGo(ListStep::WaitLink);
            return;
        }
        if (waited > kPeerBoundMs) ListFinish(RV::Outcome::Invalid, "timed out waiting for rig: READY peer-world-ready");
        return;

    case ListStep::WaitLink: {
        // The roster the player list reads: a client's row, with the link the host measured on it.
        coop::roster::Snapshot snap;
        coop::roster::GetSnapshot(snap);
        const coop::roster::Row* client = nullptr;
        for (int i = 0; i < snap.count; ++i) {
            const coop::roster::Row& r = snap.rows[i];
            if (r.connected && !r.isLocal && !r.isHost) { client = &r; break; }
        }
        if (client && client->linkKind != coop::net::LinkKind::Unknown) {
            const char* word = ui::link_format::LinkLabel(client->linkKind);
            char what[256];
            if (std::strcmp(word, "Local network") != 0) {
                std::snprintf(what, sizeof(what), "the client's row reads '%s' (link kind %s), expected 'Local network': the "
                              "rig's peers share a machine", word, coop::net::LinkKindName(client->linkKind));
                ListFinish(RV::Outcome::Fail, what);
                return;
            }
            ListFinish(RV::Outcome::Pass, "the five link words, and the client's measured link reads Local network");
            return;
        }
        if (waited > kLinkBoundMs)
            ListFinish(RV::Outcome::Invalid, client ? "timed out waiting for the client's link to be measured"
                                                    : "timed out waiting for the client to have a row in the player list");
        return;
    }

    case ListStep::Done:
        return;
    }
}

}  // namespace coop::dev::connwords_drill
