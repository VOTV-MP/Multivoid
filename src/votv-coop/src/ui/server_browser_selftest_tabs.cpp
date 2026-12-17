// ui/server_browser_selftest_tabs.cpp -- see ui/server_browser_selftest_tabs.h.

#include "ui/server_browser_selftest_tabs.h"

#include "ui/server_browser_actions.h"   // the Connect and Host buttons the verdict reads
#include "ui/server_browser_panels.h"    // the no-master notice the verdict reads
#include "ui/server_browser_tabs.h"      // the tabs the phases click

#include "coop/config/config.h"           // the ini line a tab click must have written
#include "coop/config/config_registry.h"
#include "coop/config/config_selftest.h"   // SelftestReadLiveValue
#include "coop/net/lobby_client.h"        // LobbyRow -- the rows a tab click must bring
#include "coop/net/master_slots.h"
#include "coop/net/protocol.h"            // kOfficialMaster -- the one address a test must not dial
#include "coop/session/session_manager.h"  // CopyRows
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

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

bool Aim(bool toOther, float& absX, float& absY) {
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
                "test must not contact: set VOTVCOOP_DEV_PUBLIC_MASTER to a fixture",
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
    const coop::config::IniSelftestRead before = coop::config::SelftestReadLiveValue(
        ::coop::config_registry::rows::net_master.row->key);
    g_tabIniBefore = before.found ? before.value : std::string();
    std::vector<coop::net::lobby::LobbyRow> shown;
    coop::session_manager::CopyRows(shown);
    g_namesBefore = JoinedNames(shown);
    absX = tl.X + sz.X * 0.5f;
    absY = tl.Y + sz.Y * 0.5f;
    return true;
}

bool Verify(bool toOther, bool holdExpired) {
    // The whole path, not the handler: the choice, the ini line a restart reads it back
    // from, and what the screen shows for THAT slot. A slot with an address holds the list
    // of the master it names, whose lobby names are not the ones the other tab held (the rig's two
    // masters list different names), with Connect and Host enabled; a Custom slot with none holds
    // no list, shows the notice and has both buttons disabled.
    const int want = toOther ? 1 - g_tabFrom : g_tabFrom;
    const auto masters = coop::net::master_slots::List();
    const std::string label = masters[static_cast<size_t>(want)].label;
    const std::string& wantUrl = masters[static_cast<size_t>(want)].url;
    std::vector<coop::net::lobby::LobbyRow> rows;
    coop::session_manager::CopyRows(rows);
    const bool chosen = coop::net::master_slots::SelectedIndex() == want;
    const bool listOk = wantUrl.empty() ? rows.empty()
                                        : (!rows.empty() && JoinedNames(rows) != g_namesBefore);
    const bool addressed = !wantUrl.empty();
    const auto noticeVis = U::WidgetVisibility(ui::server_browser_panels::ListNotice());
    const bool noticeOk = noticeVis.has_value() && ((*noticeVis == 0) == !addressed);
    const bool buttonsOk =
        U::WidgetIsEnabled(ui::server_browser_actions::ConnectButton()) == std::optional<bool>(addressed) &&
        U::WidgetIsEnabled(ui::server_browser_actions::HostButton()) == std::optional<bool>(addressed);
    const bool fromIt = listOk && noticeOk && buttonsOk;
    if ((!chosen || !fromIt) && !holdExpired) return false;   // the fetch is out
    const coop::config::IniSelftestRead r = coop::config::SelftestReadLiveValue(
        ::coop::config_registry::rows::net_master.row->key);
    const std::string saved = r.found ? r.value : std::string();
    // The ini keeps the choice only when the list is the player's own; one from the
    // environment (a test's) must leave the player's saved choice as it was.
    const bool remembers = coop::net::master_slots::ChoiceIsRemembered();
    const bool iniRight = remembers ? (saved == label) : (saved == g_tabIniBefore);
    const char* verdict = toOther ? "TABS" : "TABS BACK";
    if (chosen && fromIt && iniRight)
        UE_LOGW("server_browser_tabs: %s PASS -- a real click on the '%s' tab chose it, "
                "net.master='%s' (%s), and the screen shows %s (%zu server(s))",
                verdict, label.c_str(), saved.c_str(),
                remembers ? "written" : "untouched: the Custom address is the environment's",
                addressed ? "that master's list, Connect and Host enabled"
                          : "the no-master notice, Connect and Host disabled",
                rows.size());
    else
        UE_LOGE("server_browser_tabs: %s FAIL -- after a real click on '%s': chosen=%d, "
                "list=%d (%zu rows), notice=%d, buttons=%d, net.master='%s', expected "
                "'%s'. All must hold.", verdict, label.c_str(), chosen ? 1 : 0,
                listOk ? 1 : 0, rows.size(), noticeOk ? 1 : 0, buttonsOk ? 1 : 0,
                saved.c_str(), remembers ? label.c_str() : g_tabIniBefore.c_str());
    return true;
}

}  // namespace ui::server_browser_selftest::tabs
