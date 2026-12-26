// ui/server_browser_actions.cpp -- see ui/server_browser_actions.h.

#include "ui/server_browser_actions.h"

#include "l10n/l10n.h"

#include "ui/server_browser_page.h"     // whether the browser is the screen on show, and how it is closed
#include "ui/server_browser_panels.h"   // the notice line
#include "ui/services_turn_on.h"        // the Turn on press
#include "ui/browser_input_screens.h"   // where the two input doors lead
#include "ui/native_screen.h"
#include "ui/native_screen_footer.h"   // the one footer's buttons
#include "ui/server_browser_rows.h"     // the pick these act on
#include "ui/server_browser_table.h"    // a refresh repaints the table

#include "coop/dev/multiplayer_click_drill.h"      // the red arm that leaves the clicks unbound

#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"         // whether the chosen slot has a master to act on
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"          // a looked-up (UTF-8) label, widened for the native widgets

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstring>
#include <string>

namespace ui::server_browser_actions {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sm = coop::session_manager;
namespace SB = ui::server_browser_page;
namespace WC = ue_wrap::widget_click;

// The Refresh button of the top strip: 32 high, label 12, 8 from the search box.
constexpr float kRefreshW = 110.f, kRefreshH = 32.f, kGapPx = 8.f;

void* g_join    = nullptr;
void* g_refresh = nullptr;
void* g_direct  = nullptr;
void* g_code    = nullptr;
void* g_turnOn  = nullptr;
// What Join was last set to (1 enabled, 0 not), -1 for not yet: the screen is built enabled, and a rebuilt one starts over.
int g_enabledFor = -1;
// The same for Turn on, shown (1) while the list says Master server and relay is off and gone (0) otherwise; a built footer has it
// shown, so the first sync writes it.
int g_turnOnFor = -1;
// A failed write of it is said once per built footer; the next tick asks again.
bool g_turnOnWriteSaid = false;

// The last decision a handled click reached (see the header). A pointer to a string literal, so it needs no storage and cannot
// dangle.
const char* g_lastOutcome = "";

// A refresh fetches again, and sorts the list again when it arrives: the one automatic-looking action that is the player's own,
// so the one that may move rows (rows::Resort).
void DoRefresh() {
    g_lastOutcome = "refresh";
    sm::Refresh();
    ui::server_browser_rows::Resort();
    ui::server_browser_table::Sync(true);
    ui::server_browser_table::ScrollPickIntoView();   // the re-sort keeps the pick and shows it
    ui::server_browser_panels::SetNotice(l10n::T("Refreshing the server list..."));
}

// The two input doors. They author nothing themselves: the sibling window owns the value, the validation and the ini write, so a
// click here is only navigation.
void DoDirect() {
    g_lastOutcome = "direct";
    ui::browser_input_screens::Open(ui::browser_input_screens::Kind::DirectConnect);
}
void DoCode() {
    g_lastOutcome = "code";
    ui::browser_input_screens::Open(ui::browser_input_screens::Kind::JoinCode);
}
// The off notice's own button: Master server and relay is turned on where the player stands. The list is not asked here: the
// slot is on only once the change has been told, and the browser's own listener for it asks then. Here the list is marked to
// sort what arrives, as a Refresh marks it, and the status line answers the click.
void DoTurnOn() {
    g_lastOutcome = "turn_on";
    const char* const said = ui::services_turn_on::Press();
    ui::server_browser_rows::Resort();
    ui::server_browser_panels::SetNotice(said ? l10n::T(said) : l10n::T("Refreshing the server list..."));
}

// The five buttons' own clicks, caught as Slate completes them (ue_wrap/widget_click): a click is delivered only to the window
// it happened in, so no foreground test is needed, and a button the chosen slot disables raises none. The browser acts only
// while it is the screen on show, since a click delivered as it closed is stale.
void OnClicked(void* button, void* /*params*/) {
    if (!SB::IsOpen()) return;
    if (button == g_join)         Join();
    else if (button == g_refresh) DoRefresh();
    else if (button == g_direct)  DoDirect();
    else if (button == g_code)    DoCode();
    else if (button == g_turnOn)  DoTurnOn();
}

}  // namespace

bool BuildRefresh(void* strip, void* donorBtn) {
    if (!strip) return false;
    void* box = nullptr;
    g_refresh = NS::BuildSizedButton(strip, donorBtn, coop::text::FromUtf8Lossy(l10n::T("Refresh")).c_str(), NS::kFooterBtnPx,
                                     kRefreshW, kRefreshH, &box);
    if (!g_refresh) return false;
    NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, kGapPx, 0.f, 0.f, 0.f);
    return true;
}

bool BuildFooter(void* footer, void* donorBtn) {
    if (!footer) return false;
    // A row of five: the three in the middle have the context "button", so a language can name them shorter than the windows
    // they open, whose titles say the whole phrase.
    g_direct = NS::BuildFooterSecondary(footer, donorBtn, coop::text::FromUtf8Lossy(l10n::Tc("button", "Join by IP")).c_str());
    if (!g_direct) return false;
    g_code = NS::BuildFooterSecondary(footer, donorBtn, coop::text::FromUtf8Lossy(l10n::Tc("button", "Join by code")).c_str());
    if (!g_code) return false;
    g_turnOn = NS::BuildFooterSecondary(footer, donorBtn, coop::text::FromUtf8Lossy(l10n::Tc("button", "Turn on")).c_str());
    if (!g_turnOn) return false;
    void* status = NS::BuildFooterStatus(footer);
    if (!status || !ui::server_browser_panels::BuildStatus(status)) return false;
    g_join = NS::BuildFooterPrimary(footer, donorBtn, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Join")).c_str());
    return g_join != nullptr;
}

void Join() {
    // The chosen slot has no master (the Custom tab with no address): the button is disabled and the list area says why, so
    // this is the click that reached it anyway (a pointer a drill holds tests geometry, not the enabled bit).
    if (coop::net::master_slots::Selected().url.empty()) {
        coop::net::master_slots::SayIfOff("join");
        g_lastOutcome = "connect:nomaster";
        return;
    }
    coop::net::lobby::LobbyRow row;
    if (!ui::server_browser_rows::Selected(row)) {
        g_lastOutcome = "connect:none";
        ui::server_browser_panels::SetNotice(l10n::T("Pick a server from the list first."));
        return;
    }
    // A host cannot join itself. The join call refuses this too, so this is the message rather than the guard; the guard lives
    // at the one place that can enforce it.
    if (!row.lobbyId.empty() && row.lobbyId == sm::OwnLobbyId()) {
        g_lastOutcome = "connect:self";
        ui::server_browser_panels::SetNotice(l10n::T("That's your own server -- you're already hosting it."));
        return;
    }
    // The master's count says no seat is left: say so before the dial, as a sentence like the other declines. The host's own
    // admission still decides (a row is a heartbeat old), so a click that reaches it on a stale count gets the host's refusal
    // with the number.
    if (row.Full()) {
        g_lastOutcome = "connect:full";
        ui::server_browser_panels::SetNotice(l10n::T("This server is full."));
        return;
    }
    // The rows are the chosen master's, and the lobby id is its.
    const std::string master = coop::net::master_slots::Selected().url;
    // A locked row goes to the password prompt instead of straight at the host. The version is not re-checked here: the join call
    // owns the version-equality gate and refuses with the connect-failed popup, and the prompt hands the row straight back to that
    // same call, so a mismatched locked server still refuses for the version, one window later. The row is captured by value into
    // the prompt: five seconds of typing is a re-fetch and a re-sort, and the pick can be a different server by the time OK is
    // pressed.
    if (row.locked) {
        g_lastOutcome = "connect:password";
        SB::CloseNow();   // sibling hand-over, as every door out of the browser does
        ui::browser_input_screens::OpenPasswordPrompt(master, row.lobbyId, row.name, row.proto, row.game, row.gameBuild);
        return;
    }
    // Not a locked server, so anything left over from a previous prompt must not ride along: a stale password would be sent to a
    // host that never asked for one.
    sm::SetJoinPassword("");
    // The version pair rides along so the equality gate can refuse here, with the connect-failed popup, rather than letting the
    // wire gate drop the player later (rows show normally and are rejected on join).
    coop::net::Refusal refused;
    if (sm::JoinLobby(master, row.lobbyId, row.name, row.proto, row.game, row.gameBuild, &refused)) {
        g_lastOutcome = "connect:started";
        SB::Close();   // accepted: the join's cover owns the player from here
    } else if (refused.code != coop::net::EndReason::None) {
        // Refused before the start (the version gate, a build that starts no session): the connect-failed notice says it.
        g_lastOutcome = "connect:refused";
    } else {
        g_lastOutcome = "connect:busy";
        ui::server_browser_panels::SetNotice(
            l10n::T("Could not start that connection -- another action is already in flight."));
    }
}

bool BindEvents() {
    if (coop::dev::multiplayer_click_drill::ActionsBindOff()) {
        UE_LOGW("server_browser_actions: the buttons' click bind is switched off by browser_actions_bind_off");
        return true;
    }
    return g_join && g_refresh && g_direct && g_code && g_turnOn && WC::BindClicked(g_join, &OnClicked) &&
           WC::BindClicked(g_refresh, &OnClicked) && WC::BindClicked(g_direct, &OnClicked) &&
           WC::BindClicked(g_code, &OnClicked) && WC::BindClicked(g_turnOn, &OnClicked);
}

void SyncTurnOn() {
    // Turn on stands only where the list says Master server and relay is off: the notice says what it is for, the button turns
    // it on. A flag read and an int compare per call; the engine is asked on a change only, and the latch is set when the write
    // landed.
    const int offState = ui::server_browser_panels::ServicesOffNoticeShown() ? 1 : 0;
    if (!g_turnOn || g_turnOnFor == offState) return;
    if (NS::SetFooterButtonShown(g_turnOn, offState == 1)) {
        g_turnOnFor = offState;
        return;
    }
    if (!g_turnOnWriteSaid) {
        g_turnOnWriteSaid = true;
        UE_LOGW("server_browser_actions: Turn on could not be %s; it is asked again at the next menu tick",
                offState == 1 ? "shown" : "hidden");
    }
}

void SyncEnabled() {
    SyncTurnOn();
    const bool hasMaster = !coop::net::master_slots::Selected().url.empty();
    // Like the game's Play, Join waits for a picked row.
    const char* picked = ui::server_browser_rows::SelectedId();
    const int state = (hasMaster && picked && *picked) ? 1 : 0;
    // Written on a change only: the setter is a UFunction dispatch, and this runs per repaint.
    if (g_enabledFor == state) return;
    // The latch is set only when the write landed, so a refused one is tried again next repaint.
    if (!g_join) return;
    if (NS::SetFooterButtonEnabled(g_join, state == 1)) g_enabledFor = state;
}

void Forget() {
    // The click rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    WC::Unbind(g_join);
    WC::Unbind(g_refresh);
    WC::Unbind(g_direct);
    WC::Unbind(g_code);
    WC::Unbind(g_turnOn);
    g_join = g_refresh = g_direct = g_code = g_turnOn = nullptr;
    g_enabledFor = -1;
    g_turnOnFor = -1;
    g_turnOnWriteSaid = false;
}

void* JoinButton()    { return g_join; }
void* RefreshButton() { return g_refresh; }
void* TurnOnButton()  { return g_turnOn; }

const char* LastOutcome() { return g_lastOutcome; }

}  // namespace ui::server_browser_actions
