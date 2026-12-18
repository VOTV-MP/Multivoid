// ui/server_browser_actions.cpp -- see ui/server_browser_actions.h.

#include "ui/server_browser_actions.h"

#include "l10n/l10n.h"

#include "ui/server_browser_native.h"   // the selection these act on, and the notice line
#include "ui/browser_input_screens.h"   // where the two input doors lead
#include "ui/host_window_native.h"      // what HOST opens
#include "ui/native_screen.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"           // BuildButton + the palette
#include "coop/dev/multiplayer_click_drill.h"      // the red arm that leaves the clicks unbound

#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"         // whether the chosen slot has a master to act on
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"          // a looked-up (UTF-8) label, widened for the native widgets

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstring>
#include <string>

namespace ui::server_browser_actions {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sm = coop::session_manager;
namespace SB = ui::server_browser_native;

void* g_connect = nullptr;
void* g_host    = nullptr;
void* g_refresh = nullptr;
void* g_direct  = nullptr;
void* g_rename  = nullptr;
// What Connect and Host were last set to (1 enabled, 0 disabled), -1 for not yet: the screen is
// built enabled, and a rebuilt one starts over.
int g_enabledFor = -1;

// The last decision a handled click reached (see the header). A pointer to a string literal,
// so it needs no storage and cannot dangle.
const char* g_lastOutcome = "";

// Connect, and every way it can decline. The decline paths are sentences in the status pane; the
// one disabled state is the slot with no master (see SyncEnabled), where the list area says why.
void DoConnect() {
    // The chosen slot has no master (the Custom tab with no address): the button is disabled and
    // the list area says why, so this is the click that reached it anyway (a pointer a drill holds
    // tests geometry, not the enabled bit).
    if (coop::net::master_slots::Selected().url.empty()) {
        g_lastOutcome = "connect:nomaster";
        return;
    }
    coop::net::lobby::LobbyRow row;
    if (!SB::SelectedRow(row)) {
        g_lastOutcome = "connect:none";
        SB::SetNotice(l10n::T("Pick a server from the list first."));
        return;
    }
    // A host cannot join itself. The join call refuses this too, so this is the message rather
    // than the guard; the guard lives at the one place that can enforce it.
    if (!row.lobbyId.empty() && row.lobbyId == sm::OwnLobbyId()) {
        g_lastOutcome = "connect:self";
        SB::SetNotice(l10n::T("That's your own server -- you're already hosting it."));
        return;
    }
    // The master's count says no seat is left: say so before the dial, as a sentence like the other
    // declines. The host's own admission still decides (a row is a heartbeat old), so a click that
    // reaches it on a stale count gets the host's refusal with the number.
    if (row.Full()) {
        g_lastOutcome = "connect:full";
        SB::SetNotice(l10n::T("This server is full."));
        return;
    }
    // The rows are the chosen master's, and the lobby id is its.
    const std::string master = coop::net::master_slots::Selected().url;
    // A locked row goes to the password prompt instead of straight at the host. The version is
    // not re-checked here: the join call owns the version-equality gate and refuses with the
    // connect-failed popup, and the prompt hands the row straight back to that same call, so a
    // mismatched locked server still refuses for the version, one window later. The row is
    // captured by value into the prompt: five seconds of typing is a re-fetch and a re-sort,
    // and the selection can be a different server by the time OK is pressed.
    if (row.locked) {
        g_lastOutcome = "connect:password";
        SB::CloseNow();   // sibling hand-over, exactly as HOST does
        ui::browser_input_screens::OpenPasswordPrompt(master, row.lobbyId, row.name,
                                                      row.proto, row.game, row.gameBuild);
        return;
    }
    // Not a locked server, so anything left over from a previous prompt must not ride along: a
    // stale password would be sent to a host that never asked for one.
    sm::SetJoinPassword("");
    // The version pair rides along so the equality gate can refuse here, with the connect-failed
    // popup, rather than letting the wire gate drop the player later (rows show normally and are
    // rejected on join).
    coop::net::Refusal refused;
    if (sm::JoinLobby(master, row.lobbyId, row.name, row.proto, row.game, row.gameBuild, &refused)) {
        g_lastOutcome = "connect:started";
        SB::Close();   // accepted: the loading screen owns the player from here
    } else if (refused.code != coop::net::EndReason::None) {
        // Refused before the start (the version gate, a build that starts no session): the
        // connect-failed notice says it.
        g_lastOutcome = "connect:refused";
    } else {
        g_lastOutcome = "connect:busy";
        SB::SetNotice(l10n::T("Could not start that connection -- another action is already "
                              "in flight."));
    }
}

// Host opens the native host window, where the world and the connection type are chosen. It
// hosts nothing itself: the one host action in the tree is the session manager's host call,
// and that window is what makes it. The browser closes first and synchronously, and that
// order is the whole correctness of this function: both screens are children of one
// switcher, and the window records the index it replaces so its Back can restore it, so the
// browser must already be gone when the window opens, or Back returns the player to a
// browser that is no longer listening and cannot be closed (see CloseNow's declaration).
// Deliberately a one-way door: Back from the hosting window returns to the main menu, not
// to the browser, the same behaviour every native sub-screen has.
void DoHost() {
    if (coop::net::master_slots::Selected().url.empty()) {   // as DoConnect: nowhere to list the game
        g_lastOutcome = "host:nomaster";
        return;
    }
    g_lastOutcome = "host";
    SB::CloseNow();
    ui::host_window_native::Open();
}

void DoRefresh() {
    g_lastOutcome = "refresh";
    sm::Refresh();
    SB::SetNotice(l10n::T("Refreshing the server list..."));
}

// The two input doors. They author nothing themselves: the sibling window owns the value,
// the validation and the ini write, so a click here is only navigation. The browser itself
// has no text entry; it lists servers and acts on one, and typing happens in its own window.
void DoDirect() {
    g_lastOutcome = "direct";
    ui::browser_input_screens::Open(ui::browser_input_screens::Kind::DirectConnect);
}
void DoRename() {
    g_lastOutcome = "rename";
    ui::browser_input_screens::Open(ui::browser_input_screens::Kind::ChangeName);
}

}  // namespace

bool BuildConnect(void* parent, void* donorBtn) {
    if (!parent) return false;
    // One button, under the panel that describes what it will do. It is the confirm of this
    // screen, so it is the widest and it sits alone: the details panel names a server and this
    // is the sentence's verb.
    void* rowBox = NS::Spawn(L"SizeBox", parent);
    void* row    = rowBox ? NS::Spawn(L"HorizontalBox", rowBox) : nullptr;
    if (!rowBox || !row) return false;
    U::SetSizeBoxHeight(rowBox, 46.f);
    U::SetContent(rowBox, row);
    if (void* s = NS::AddVFill(parent, rowBox, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);
    g_connect = NS::BuildButton(row, donorBtn, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Connect")).c_str(),
                                NS::kBtnFontPx);
    if (!g_connect) {
        UE_LOGE("server_browser_actions: could not build CONNECT -- the screen would have "
                "no way to join the server it is describing");
        return false;
    }
    NS::SetHSlot(NS::SlotOf(g_connect), 1.f, NS::kFill, NS::kFill);
    return true;
}

bool Build(void* parent, void* donorBtn) {
    if (!parent) return false;
    // The cell table: the actions that are not about the selected row. Connect is not here; it
    // acts on whatever the player picked, which the details panel describes, so it lives under
    // that panel. What is left is everything true regardless of the selection: connect by
    // address, host your own, rename yourself, refetch the list. Sentence case, never caps: the
    // game uppercases no button label anywhere, and shouting was the single loudest way our
    // chrome read as foreign.
    struct Cell { const char* label; void** out; };
    const Cell cells[] = {
        {L10N_MARK("Direct connect"), &g_direct},
        {L10N_MARK("Host game"),      &g_host},
        {L10N_MARK("Change name"),    &g_rename},
        {L10N_MARK("Update list"),    &g_refresh},
    };
    const int cellCount = static_cast<int>(sizeof(cells) / sizeof(cells[0]));

    // The row width divides the cells evenly; it is not a constant. At a fixed three per row,
    // four cells render as a row of three and then one button stretched across the whole width,
    // which reads as a mistake rather than a grid. Four go two by two; anything else keeps three.
    const int   kPerRow = (cellCount == 4) ? 2 : (cellCount < 3 ? cellCount : 3);
    constexpr float kRowH   = 46.f;   // large, the way the save browser's action block is
    void* row = nullptr;
    const int n = cellCount;
    for (int i = 0; i < n; ++i) {
        if (i % kPerRow == 0) {
            // The height is the row's, not each cell's. A size box per button would hand
            // BuildButton a size box as its parent, and BuildButton attaches its own child and then
            // writes horizontal box slot offsets into whatever slot it got, which on a size box
            // slot is a wrong-offset write into a neighbouring field. One size box around the row
            // gives every button in it the same height.
            void* rowBox = NS::Spawn(L"SizeBox", parent);
            row = rowBox ? NS::Spawn(L"HorizontalBox", rowBox) : nullptr;
            if (!rowBox || !row) return false;
            U::SetSizeBoxHeight(rowBox, kRowH);
            U::SetContent(rowBox, row);
            if (void* s = NS::AddVFill(parent, rowBox, 0.f, NS::kFill, NS::kTop))
                NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);
        }
        void* btn = NS::BuildButton(row, donorBtn, coop::text::FromUtf8Lossy(l10n::T(cells[i].label)).c_str(),
                                    NS::kBtnFontPx);
        if (!btn) {
            UE_LOGE("server_browser_actions: could not build the '%s' action -- the grid "
                    "would ship with a hole", cells[i].label);
            return false;
        }
        // BuildButton centres its button in an auto-sized slot, right for a footer bar and wrong
        // for a grid: the cells must be equal and must fill the row. Its slot is reconfigured
        // rather than re-created, since the widget is already attached.
        void* s = NS::SlotOf(btn);
        NS::SetHSlot(s, 1.f, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding,
                           0.f, 0.f, (i % kPerRow == kPerRow - 1 || i == n - 1) ? 0.f : 4.f,
                           0.f);
        *cells[i].out = btn;
    }
    return true;
}

// The five buttons' own clicks, caught as Slate completes them (ue_wrap/widget_click): a click is delivered only to the
// window it happened in, so no foreground test is needed, and a button the chosen slot disables raises none. The browser
// acts only while it is the screen on show, since a click delivered as it closed is stale.
namespace {
void OnClicked(void* button, void* /*params*/) {
    if (!SB::IsOpen()) return;
    if (button == g_connect)      DoConnect();
    else if (button == g_host)    DoHost();
    else if (button == g_refresh) DoRefresh();
    else if (button == g_direct)  DoDirect();
    else if (button == g_rename)  DoRename();
}
}  // namespace

bool BindEvents() {
    if (coop::dev::multiplayer_click_drill::ActionsBindOff()) {
        UE_LOGW("server_browser_actions: the buttons' click bind is switched off by browser_actions_bind_off");
        return true;
    }
    namespace WC = ue_wrap::widget_click;
    return g_connect && g_host && g_refresh && g_direct && g_rename && WC::BindClicked(g_connect, &OnClicked) &&
           WC::BindClicked(g_host, &OnClicked) && WC::BindClicked(g_refresh, &OnClicked) &&
           WC::BindClicked(g_direct, &OnClicked) && WC::BindClicked(g_rename, &OnClicked);
}

void SyncEnabled() {
    const bool hasMaster = !coop::net::master_slots::Selected().url.empty();
    // Written on a change only: the setter is a UFunction dispatch, and this runs per repaint.
    if (g_enabledFor == (hasMaster ? 1 : 0)) return;
    // The latch is set only when both writes landed, so a refused one is tried again next repaint.
    if (!g_connect || !g_host) return;
    const bool wroteConnect = U::SetWidgetEnabled(g_connect, hasMaster);
    const bool wroteHost    = U::SetWidgetEnabled(g_host, hasMaster);
    if (wroteConnect && wroteHost) g_enabledFor = hasMaster ? 1 : 0;
}

void Forget() {
    // The click rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    namespace WC = ue_wrap::widget_click;
    WC::Unbind(g_connect);
    WC::Unbind(g_host);
    WC::Unbind(g_refresh);
    WC::Unbind(g_direct);
    WC::Unbind(g_rename);
    g_connect = g_host = g_refresh = g_direct = g_rename = nullptr;
    g_enabledFor = -1;
}

void* HostButton()    { return g_host; }
void* ConnectButton() { return g_connect; }
void* RefreshButton() { return g_refresh; }

const char* LastOutcome() { return g_lastOutcome; }

}  // namespace ui::server_browser_actions
