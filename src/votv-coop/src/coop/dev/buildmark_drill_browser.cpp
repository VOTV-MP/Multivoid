// coop/dev/buildmark_drill_browser.cpp -- the server browser's half of the build mark's proof. See
// coop/dev/buildmark_drill.h.

#include "coop/dev/buildmark_drill.h"

#include "buildmark_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/build_trust/build_trust.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/net/lobby_client.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "l10n/l10n.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_pane.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_surface.h"
#include "ui/server_browser_table.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::buildmark_drill {
namespace {

namespace RV    = coop::rig_verdict;
namespace Rows  = ui::server_browser_rows;
namespace Table = ui::server_browser_table;
namespace Pane  = ui::server_browser_pane;
namespace sm    = coop::session_manager;

constexpr const char* kTag = "buildmark-browser";
// Every step is bounded from its own start; a bound only says INVALID.
constexpr uint64_t kBoundMs = 90000;

// The rows of the rig's fake master (--build-marks) and whether each must read as unsigned. The last one visited is an
// unsigned one, so the screen the picture is taken of shows the line.
struct Fixture {
    const char* id;
    bool unsignedBuild;
};
constexpr Fixture kRows[] = {
    {"mark-a", false},       // a claim the test key signed
    {"mark-key0", true},     // a claim with key id 0
    {"mark-unheld", false},  // a key id this build does not hold: unknown
    {"mark-none", false},    // no claim: unknown
    {"mark-u", true},        // a claim under the test key with a signature that does not verify
};
constexpr int kRowCount = static_cast<int>(std::size(kRows));
constexpr const char* kNote =
    "This server's copy of the mod carries no signature of a Multivoid release. A build someone compiled themselves "
    "looks the same.";

enum class At { WaitReady, WaitShown, Find, OpenMore, Scroll, PressRow, Read, Done };

const char* Waits(At at) {
    switch (at) {
    case At::WaitReady: return "the Join a game button to be injected";
    case At::WaitShown: return "the browser to show with the master's list painted";
    case At::Find:      return "the fixture's rows";
    case At::OpenMore:  return "More info to be pressed";
    case At::Scroll:    return "the row to be scrolled into view";
    case At::PressRow:  return "the row to be pressed";
    case At::Read:      return "More info's lines to be read";
    case At::Done:      return "nothing";
    }
    return "?";
}

bool Armed() {
    static const bool on =
        coop::config::ResolveEnum(::coop::config_registry::rows::buildmark_drill) == "browser";
    return on;
}

// Game thread only: the menu tick.
At              g_at = At::WaitReady;
uint64_t        g_atMs = 0;  // when the current step began
int             g_row = 0;   // the fixture row being read
detail::Pointer g_pointer;

void Go(At at) {
    g_at = at;
    g_atMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const std::string& what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what.c_str());
    Go(At::Done);
}

// The shown row that shows `id` now, or -1.
int IndexOf(const char* id) {
    const int n = Rows::ShownRows();
    for (int i = 0; i < n; ++i)
        if (std::string(Rows::RowId(i)) == id) return i;
    return -1;
}

bool Pressed(void* widget, const char* what) {
    const char* why = nullptr;
    const detail::Press r = detail::Step(g_pointer, widget, what, why);
    if (r == detail::Press::Failed) Finish(RV::Outcome::Invalid, why);
    return r == detail::Press::Done;
}

// The build number of the row's own facts, as the master served it.
int ProtoOf(const char* id) {
    std::vector<coop::net::lobby::LobbyRow> rows;
    sm::CopyRows(rows);
    for (const auto& r : rows)
        if (r.lobbyId == id) return r.proto;
    return 0;
}

void ReadyStep(void* menu) {
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
    if (!coop::build_trust::TrustsTestKey()) {
        Finish(RV::Outcome::Invalid, "the fixture is signed with the test key: run with build_trust_test_key=1");
        return;
    }
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    ui::server_browser_surface::Open();
    Go(At::WaitShown);
}

// The drawn value and line of the picked row against what the fixture row must read.
void ReadStep() {
    const Fixture& f = kRows[g_row];
    std::string value, note;
    const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(Pane::BuildNoteLine());
    if (!detail::ReadText(Pane::MultivoidLine(), value) || !vis) {
        Finish(RV::Outcome::Invalid, "More info's Multivoid value or its line could not be read");
        return;
    }
    const bool shown = *vis != 1;  // ESlateVisibility::Collapsed
    if (shown && !detail::ReadText(Pane::BuildNoteLine(), note)) {
        Finish(RV::Outcome::Invalid, "the line under Multivoid could not be read");
        return;
    }
    UE_LOGI("buildmark: browser %s value=\"%s\" note=%d", f.id, value.c_str(), shown ? 1 : 0);
    const int proto = ProtoOf(f.id);
    if (proto <= 0) {
        Finish(RV::Outcome::Invalid, std::string("the row ") + f.id + " carries no build number");
        return;
    }
    const std::string plain = "b" + std::to_string(proto);
    const bool english = l10n::ActiveLocale()[0] == '\0';
    bool valueOk = value == plain;
    if (f.unsignedBuild)
        valueOk = english ? value == plain + ", unsigned build"
                          : value.size() > plain.size() && value.compare(0, plain.size(), plain) == 0;
    if (!valueOk) {
        Finish(RV::Outcome::Fail, std::string("row ") + f.id + ": the Multivoid value reads '" + value + "'");
        return;
    }
    if (shown != f.unsignedBuild || (shown && english && note != kNote)) {
        Finish(RV::Outcome::Fail, std::string("row ") + f.id + ": the line under Multivoid " +
                                      (shown ? "reads '" + note + "'" : std::string("is not shown")));
        return;
    }
    if (++g_row < kRowCount) {
        Go(At::Scroll);
        return;
    }
    // The rig captures the window on this line; the screen still shows the last row.
    UE_LOGI("rig: SHOT buildmark-browser-unsigned-%s", english ? "en" : l10n::ActiveLocale());
    Finish(RV::Outcome::Pass, "the five rows read as their claims say");
}

}  // namespace

void TickBrowser(void* menu, bool shown) {
    if (!Armed() || g_at == At::Done || !menu) return;
    if (g_atMs == 0) g_atMs = ::GetTickCount64();
    if (::GetTickCount64() - g_atMs > kBoundMs) {
        Finish(RV::Outcome::Invalid, std::string("timed out waiting for ") + Waits(g_at));
        return;
    }
    switch (g_at) {
    case At::WaitReady:
        ReadyStep(menu);
        return;
    case At::WaitShown:
        if (shown && sm::RowsHaveData() && sm::RowsGeneration() == Rows::PaintedGeneration()) Go(At::Find);
        return;
    case At::Find:
        for (const Fixture& f : kRows) {
            if (IndexOf(f.id) >= 0) continue;
            Finish(RV::Outcome::Invalid,
                   std::string("the master does not serve the --build-marks rows: no shown row ") + f.id);
            return;
        }
        Go(At::OpenMore);
        return;
    case At::OpenMore:
        // A press begun is followed to its end though the section opens inside it: the row's press starts from a free pointer.
        if (g_pointer.phase == 0 && Pane::Open() == Pane::Section::MoreInfo) {
            Go(At::Scroll);
            return;
        }
        if (Pressed(Pane::MoreInfoHeader(), "the More info header") && Pane::Open() != Pane::Section::MoreInfo)
            Finish(RV::Outcome::Fail, "a click on More info was handled and the section did not open");
        return;
    case At::Scroll: {
        const int idx = IndexOf(kRows[g_row].id);
        if (idx < 0 || !Table::RowList().ScrollToRank(idx)) {
            Finish(RV::Outcome::Invalid, std::string("the row ") + kRows[g_row].id + " could not be scrolled to");
            return;
        }
        Go(At::PressRow);
        return;
    }
    case At::PressRow: {
        const int idx = IndexOf(kRows[g_row].id);
        if (idx < 0) {
            Finish(RV::Outcome::Invalid, std::string("the row ") + kRows[g_row].id + " left the list");
            return;
        }
        if (!Pressed(Table::RowList().ButtonOfRank(idx), "the row")) return;
        if (std::string(Rows::SelectedId()) != kRows[g_row].id) {
            Finish(RV::Outcome::Fail,
                   std::string("a click on row ") + kRows[g_row].id + " was handled and it was not chosen");
            return;
        }
        Go(At::Read);
        return;
    }
    case At::Read:
        ReadStep();
        return;
    case At::Done:
        return;
    }
}

void OnBrowserGone() {
    // Before the pointer is held nothing leaks, and the run waits on its own bound; held, no tick will give it back.
    if (!Armed() || g_at == At::Done || !ui::native_pointer::Held()) return;
    Finish(RV::Outcome::Invalid, std::string("the menu was destroyed while waiting for ") + Waits(g_at));
}

}  // namespace coop::dev::buildmark_drill
