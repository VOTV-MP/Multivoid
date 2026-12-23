// coop/dev/picture_drill_line.cpp -- see coop/dev/picture_drill_line.h.

#include "coop/dev/picture_drill_line.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/net/net_stats.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/widget_state.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/net_stats_panel.h"
#include "ui/pause_menu_state.h"

#include <cstdint>
#include <string>

namespace coop::dev::picture_drill_line {
namespace {

namespace RV = coop::rig_verdict;
namespace NP = ui::net_stats_panel;
namespace NT = coop::net::net_stats;
namespace TH = coop::content_policy::transfer_hud;

constexpr uint8_t kCollapsed = 1;  // ESlateVisibility

bool g_done = false;
bool g_inFlight = false;  // a tick saw a download in flight
bool g_seen = false;      // and its line with its words
int g_owed = 0;           // ticks of the download the line was owed and not up

void Finish(RV::Outcome outcome, const char* why) {
    const char* const word = outcome == RV::Outcome::Pass ? "PASS" : outcome == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("[PICTURE-LINE] %s: %s", word, why);
    RV::Say("picture-line", outcome, "%s", why);
    g_done = true;
}

// Whether the panel could put a line up: what its own tick needs besides the download.
bool PanelMayShow() {
    NT::Snapshot s;
    NT::Get(s);
    return !ui::pause_menu_state::IsPauseMenuOpen() && s.connected && s.peers > 0;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::picture_drill_line);
    if (!on || g_done || !session || !session->running() || session->role() == coop::net::Role::Host) return;
    const bool active = TH::Active();
    if (!active && !g_inFlight) return;
    const NP::View view = NP::Look();
    const bool up = view.shown && view.transfer &&
                    ue_wrap::umg::WidgetVisibility(view.transfer).value_or(kCollapsed) != kCollapsed;
    if (active) {
        if (!g_inFlight) {
            g_inFlight = true;
            if (NP::Enabled())
                return Finish(RV::Outcome::Invalid, "ui.netstats is on: run with it off, so the line is shown to stand without it");
            if (l10n::ActiveLocale()[0] != '\0')
                return Finish(RV::Outcome::Invalid, "the interface is not in English (run with ui.language=en)");
            UE_LOGI("[PICTURE-LINE] a picture download is in flight");
        }
        std::wstring text;
        if (up && ui::mod_settings::calls::GetText(view.transfer, L"TextBlock", L"GetText", text) &&
            text.find(L"downloading pictures") != std::wstring::npos) {
            if (!g_seen) UE_LOGI("[PICTURE-LINE] the line is up: %ls", text.c_str());
            g_seen = true;
            return;
        }
        // The second owed tick judges: at the first one the panel may not yet have had the connection this tick reads.
        if (PanelMayShow() && ++g_owed >= 2) Finish(RV::Outcome::Fail, "a picture download is in flight and no line says so");
        return;
    }
    if (up) return Finish(RV::Outcome::Fail, "the last picture arrived and the download's line still stands");
    if (g_seen) return Finish(RV::Outcome::Pass, "the line said the download while it ran and went when the last arrived");
    Finish(RV::Outcome::Invalid, g_owed > 0 ? "the download ended after one tick with no line, too few to judge"
                                            : "the download ran while the panel could show no line (pause menu or no connection)");
}

void OnDisconnect() {
    g_done = g_inFlight = g_seen = false;
    g_owed = 0;
}

}  // namespace coop::dev::picture_drill_line
