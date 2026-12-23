// ui/server_browser_selftest_tabs.cpp -- see ui/server_browser_selftest_tabs.h.

#include "ui/server_browser_selftest_tabs.h"

#include "ui/server_browser_actions.h"   // the Join button the verdict reads
#include "ui/server_browser_native.h"    // the picked row, which Connect waits for
#include "ui/server_browser_panels.h"    // the no-master notice the verdict reads
#include "ui/server_browser_tabs.h"      // the tabs the phases click

#include "coop/config/config.h"           // the ini line a tab click must have written
#include "coop/config/config_registry.h"
#include "coop/config/config_selftest.h"   // SelftestReadLiveValue
#include "coop/dev/posted_click.h"        // LostClick -- the trace of a click with no effect
#include "coop/net/lobby_client.h"        // LobbyRow -- the rows a tab click must bring
#include "coop/net/master_slots.h"
#include "coop/net/protocol.h"            // kOfficialMaster -- the one address a test must not dial
#include "coop/session/session_manager.h"  // CopyRows
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace ui::server_browser_selftest::tabs {
namespace {

namespace U = ue_wrap::umg;

// The ini's net.master before a tab click, which a Custom address from the environment must leave as it was.
std::string g_tabIniBefore;
// The slot shown when the TABS phases began: the TABS BACK click returns to it.
int g_tabFrom = 0;
// The lobby names the list shown at the moment of a click holds, which the list after the click
// must not hold: the two masters' lists differ, so an unchanged one is the old master's.
std::string g_namesBefore;

std::string JoinedNames(const std::vector<coop::net::lobby::LobbyRow>& rows) {
    std::string out;
    for (const auto& r : rows) { out += r.name; out += '\n'; }
    return out;
}

}  // namespace

void* Target(bool toOther) { return ui::server_browser_tabs::Tab(toOther ? 1 - g_tabFrom : g_tabFrom); }

bool Prepare(bool toOther) {
    if (toOther) g_tabFrom = coop::net::master_slots::SelectedIndex();
    const int want = toOther ? 1 - g_tabFrom : g_tabFrom;
    if (ui::server_browser_tabs::Count() != 2) {
        UE_LOGE("server_browser_tabs: TABS FAIL -- the browser built %d tab(s), not Public "
                "and Custom", ui::server_browser_tabs::Count());
        return false;
    }
    // A lab run must reach production on neither tab: dev.public_master_override says where the
    // Public slot answers, and the click is not made while it still names the production master.
    if (coop::net::master_slots::List()[static_cast<size_t>(want)].url == coop::net::kOfficialMaster) {
        UE_LOGE("server_browser_tabs: TABS FAIL -- the '%s' tab is the production master, which a "
                "test must not contact: set VOTVCOOP_DEV_PUBLIC_MASTER to a fixture "
                "(it is read only with [dev] devkeys=1)",
                coop::net::master_slots::List()[static_cast<size_t>(want)].label.c_str());
        return false;
    }
    void* tab = ui::server_browser_tabs::Tab(want);
    ue_wrap::FVector2D tl{}, sz{};
    if (!tab || !U::WidgetScreenRect(tab, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
        UE_LOGE("server_browser_tabs: TABS FAIL -- tab %d reports no usable geometry "
                "(%p %.0fx%.0f): the master cannot be changed by pointer",
                want, tab, sz.X, sz.Y);
        return false;
    }
    // The Public slot is the one a lab must point at a fixture: with no address it has nothing to show
    // and would pass as a slot with no master, which only the Custom slot may be.
    if (want == coop::net::master_slots::kOfficialIndex &&
        coop::net::master_slots::List()[static_cast<size_t>(want)].url.empty()) {
        UE_LOGE("server_browser_tabs: TABS FAIL -- the Public slot has no address: the dev override "
                "VOTVCOOP_DEV_PUBLIC_MASTER is set to something the client cannot dial");
        return false;
    }
    const coop::config::IniSelftestRead before = coop::config::SelftestReadLiveValue(
        ::coop::config_registry::rows::net_master.row->key);
    g_tabIniBefore = before.found ? before.value : std::string();
    std::vector<coop::net::lobby::LobbyRow> shown;
    coop::session_manager::CopyRows(shown);
    g_namesBefore = JoinedNames(shown);
    return true;
}

Verdict Verify(bool toOther, bool holdExpired) {
    // The whole path, not the handler: the choice, the ini line a restart reads it back from, and
    // what the screen shows for THAT slot. A slot with an address holds the list of the master it
    // names, whose lobby names are not the ones the other tab held (the rig's two masters list
    // different names), with Join enabled once a row is picked; a Custom slot with none holds no list,
    // shows the notice and has Join disabled.
    const int want = toOther ? 1 - g_tabFrom : g_tabFrom;
    const auto masters = coop::net::master_slots::List();
    const std::string label = masters[static_cast<size_t>(want)].label;
    const std::string& wantUrl = masters[static_cast<size_t>(want)].url;
    const bool addressed = !wantUrl.empty();
    const char* verdict = toOther ? "TABS" : "TABS BACK";
    auto stop = [&](bool fail, const char* what) {
        if (fail) UE_LOGE("server_browser_tabs: %s FAIL -- after a posted click on '%s': %s", verdict, label.c_str(), what);
        else      UE_LOGE("server_browser_tabs: %s INVALID -- after a posted click on '%s': %s (the wait ran "
                          "out with nothing decided)", verdict, label.c_str(), what);
        return Verdict::Stopped;
    };
    // The click has been handled by now, and a tab is chosen inside its handler: a slot not chosen never will be.
    if (coop::net::master_slots::SelectedIndex() != want) {
        coop::dev::posted_click::LostClick();
        return stop(true, "the click was handled and did not choose the tab");
    }

    // Written inside the click handler, so it is decidable the moment the tab is chosen.
    const coop::config::IniSelftestRead r = coop::config::SelftestReadLiveValue(
        ::coop::config_registry::rows::net_master.row->key);
    const std::string saved = r.found ? r.value : std::string();
    // The ini keeps the choice only when the list is the player's own; one from the
    // environment (a test's) must leave the player's saved choice as it was.
    const bool remembers = coop::net::master_slots::ChoiceIsRemembered();
    if (remembers ? (saved != label) : (saved != g_tabIniBefore)) {
        char what[256];
        std::snprintf(what, sizeof(what), "net.master is '%s', expected '%s'", saved.c_str(),
                      remembers ? label.c_str() : g_tabIniBefore.c_str());
        return stop(true, what);
    }

    std::vector<coop::net::lobby::LobbyRow> rows;
    coop::session_manager::CopyRows(rows);
    const auto noticeVis = U::WidgetVisibility(ui::server_browser_panels::ListNotice());
    const bool noticeOk = noticeVis.has_value() && ((*noticeVis == 0) == !addressed);
    // Connect needs a picked row besides the address, and a slot switch drops the pick.
    const char* picked = ui::server_browser_native::SelectedRowId();
    const bool connectWanted = addressed && picked && *picked;
    const bool buttonsOk =
        U::WidgetIsEnabled(ui::server_browser_actions::JoinButton()) == std::optional<bool>(connectWanted);
    if (addressed && rows.empty()) {
        // No list, and the master has not answered: the panes' own alarm is the event that says it never will.
        if (coop::session_manager::FetchFailures() >= ui::server_browser_panels::kUnreachableAlarmFailures)
            return stop(true, "the master did not answer, so no list arrived");
        return holdExpired ? stop(false, "no list has arrived yet") : Verdict::Waiting;
    }
    if (addressed && JoinedNames(rows) == g_namesBefore)
        return stop(true, "the list that arrived holds the lobby names the other tab held: the wrong "
                          "master's list");
    if (!addressed && !rows.empty())
        return stop(true, "a slot with no master holds rows");
    if (!noticeOk || !buttonsOk)   // the panes repaint at 1 Hz: a wait, then INVALID at the bound
        return holdExpired ? stop(false, "the notice or the buttons did not settle") : Verdict::Waiting;

    UE_LOGW("server_browser_tabs: %s PASS -- a posted click on the '%s' tab chose it, "
            "net.master='%s' (%s), and the screen shows %s (%zu server(s))",
            verdict, label.c_str(), saved.c_str(),
            remembers ? "written" : "untouched: the Custom address is the environment's",
            addressed ? "that master's list, Join as the pick allows"
                      : "the no-master notice, Join disabled",
            rows.size());
    return Verdict::Passed;
}

}  // namespace ui::server_browser_selftest::tabs
