// ui/host_session_settings.cpp -- the "Host this game" window (the header says what it is). Built on ui/native_window_frame (the
// dialogs' window) and ui/native_screen_rows, shown through ui/native_surface as a modal over the game's own slot screen: the
// menu's switcher stays on the slot page the whole time, and the window is built when the host bar's click opens it.

#include "ui/host_session_settings.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hs_drill.h"          // the drill's red-arm seam
#include "coop/net/lobby_password.h"    // the password the lock mints
#include "coop/net/master_slots.h"      // whether Online services hold the chosen server list back
#include "coop/net/online_services.h"   // and the change of that switch
#include "coop/net/protocol.h"          // kDefaultPort, for the drill's red
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/session/session_manager.h"   // Nickname: the default session name
#include "coop/text/utf8_codec.h"
#include "host_session_settings_state.h"  // the state the build half shares
#include "ui/native_dialog.h"
#include "ui/native_screen_rows.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ui/services_turn_on.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::host_session_settings {

// The state the build half (host_session_settings_build.cpp) writes, shared through
// host_session_settings_state.h. Game thread only.
namespace detail {
void* g_backBtn  = nullptr;
void* g_hostBtn  = nullptr;
void* g_turnOnBtn = nullptr;
void* g_status   = nullptr;
void* g_whoBtn   = nullptr;
void* g_hostingBtn = nullptr;
void* g_listedBtn  = nullptr;
void* g_listedImage = nullptr;
void* g_portText = nullptr;
TF::Field* g_pwField   = nullptr;
TF::Field* g_nameField = nullptr;

void ReleaseScreen() {
    TF::Release(g_nameField); g_nameField = nullptr;
    TF::Release(g_pwField);   g_pwField   = nullptr;
    // The click rows of the buttons: a row left in the table would keep answering for a widget that is gone.
    for (void* b : {g_backBtn, g_hostBtn, g_turnOnBtn, g_whoBtn, g_hostingBtn, g_listedBtn}) ue_wrap::widget_click::Unbind(b);
    g_backBtn = nullptr; g_hostBtn = nullptr; g_turnOnBtn = nullptr;
    g_whoBtn = nullptr; g_hostingBtn = nullptr; g_listedBtn = nullptr;
    g_listedImage = nullptr;
    g_portText = nullptr;
    g_status = nullptr;
}
}  // namespace detail

namespace {

using namespace detail;

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace NR = ui::native_screen_rows;
namespace SF = ui::native_surface;
namespace WF = ui::native_window_frame;
namespace SSS = ue_wrap::save_slots_screen;
namespace cfg = coop::config;


using ue_wrap::FLinearColor;

const FLinearColor kText = NS::Text();
const FLinearColor kBad  = NS::Bad();

// ---- state (game thread only) ----

// The window's place on the viewport: valid from the open until it is closed or the surface released it.
SF::Handle g_surface;

// The three answers, set from the rows when the window shows and by the controls after. Read through these: the mapping of
// control to meaning lives here.
bool g_locked = false;   // Who may join: Anyone (false) / Password
bool g_direct = false;   // Hosted with: Automatic (false) / Open port
bool g_listed = true;    // Show in the server browser, which only an Open port game can choose

// Whether the window is writing a field itself: the password field's change event is then not the player's.
bool g_writing = false;

// The line the window opened with.
std::string g_infoLine;

// ---- helpers ----

std::wstring Widen(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

// The status line last written, string and colour (a refusal turns it red, so a text-only cache would suppress that repaint).
// Cleared with each window: it caches for a UTextBlock that goes with the window.
std::wstring g_lastStatus;
FLinearColor g_lastStatusColor{};
bool         g_haveStatus = false;

void SetStatus(const std::wstring& t, const FLinearColor& col) {
    if (!g_status) return;
    if (g_haveStatus && t == g_lastStatus && col.R == g_lastStatusColor.R && col.G == g_lastStatusColor.G &&
        col.B == g_lastStatusColor.B)
        return;
    g_lastStatus = t;
    g_lastStatusColor = col;
    g_haveStatus = true;
    E::SetWidgetText(g_status, t.c_str());
    E::SetTextBlockColorDispatch(g_status, col);
}

// Whether Online services hold the chosen server list back: only an unlisted Open port game can start then (host_start).
bool HeldBack() { return coop::net::master_slots::ServicesOffFor(coop::net::master_slots::Selected().url); }

// The line of a window with no outcome to say.
std::wstring InfoText() { return Widen(HeldBack() ? ServicesOffLine() : g_infoLine); }

// The Turn on button stands only while the switch holds the list back.
void ShowTurnOn() {
    if (!WF::SetButtonShown(g_turnOnBtn, HeldBack()))
        UE_LOGW("host_session_settings: the Turn on button could not be shown or hidden");
}

// The Online services switch changed while the window stands. The line follows it unless it says something else, such as what
// the Turn on press had to say.
void OnServicesChanged() {
    if (!g_surface.valid()) return;
    ShowTurnOn();
    if (g_haveStatus && (g_lastStatus == Widen(ServicesOffLine()) || g_lastStatus == Widen(g_infoLine)))
        SetStatus(InfoText(), kText);
}

// The Turn on press writes the switch on; the change itself arrives at OnServicesChanged.
void TurnOn() {
    if (const char* said = ui::services_turn_on::Press()) SetStatus(Wide(l10n::T(said)), kBad);
}

// The notice sink (host_notice::SetWindowSink): while the window is open an outcome of hosting reads on its status line.
bool PaintNotice(const std::string& text, bool failed) {
    if (!IsOpen() || !g_status) return false;
    SetStatus(Widen(text), failed ? kBad : kText);
    return true;
}

// The default session name: what the browser lists a server by, "<nick>'s game", derived where the row is read.
std::string DefaultName() {
    const std::string nick = coop::session_manager::Nickname();
    return nick.empty() ? std::string("Multivoid game") : nick + "'s game";
}

// The controls, painted from the three answers. The listing is the Automatic game's own truth (the server list is how friends
// find it), shown ticked and not editable; an Open port game chooses.
void Repaint() {
    NR::SetValueText(g_whoBtn, g_locked ? Wide(l10n::T("Password")).c_str() : Wide(l10n::T("Anyone")).c_str());
    NR::SetValueText(g_hostingBtn, g_direct ? Wide(l10n::T("Open port")).c_str() : Wide(l10n::T("Automatic")).c_str());
    NR::SetCheck(g_listedImage, g_direct ? g_listed : true);
    U::SetWidgetEnabled(g_listedBtn, g_direct);
    // The port an Open port game will listen on. An Automatic game needs one only when it falls back to hosting by address, so its
    // row stays, greyed, and says "usually"; the window keeps its size.
    char port[64];
    if (g_direct) {
        // The drill's red arm paints the default port whatever net.port says.
        const uint16_t listen = coop::dev::hs_drill::PortRowFixed() ? coop::net::kDefaultPort : coop::host_start::PlayerListenPort();
        l10n::Fmt(port, sizeof(port), l10n::T("%u (UDP)"), static_cast<unsigned>(listen));
    }
    E::SetWidgetText(g_portText, Wide(g_direct ? port : l10n::T("usually not needed")).c_str());
    U::SetWidgetEnabled(g_portText, g_direct);
}

// Turning the lock on mints a password at once (an empty box at this moment is how "1234" happens), but only when the box is
// empty, so toggling off and on keeps a value the player typed or already gave out.
void SetLocked(bool locked) {
    if (locked == g_locked) return;
    g_locked = locked;
    if (g_locked && TF::Text(g_pwField).empty()) {
        const std::string pw = coop::net::lobby_password::Generate();
        if (pw.empty()) {
            // Fail closed: the RNG refused, so the lock stays off; a padlock with no secret is a false promise.
            g_locked = false;
            SetStatus(Wide(l10n::T("Could not generate a password on this system -- the lock stays off.")), kBad);
            Repaint();
            return;
        }
        g_writing = true;
        TF::SetText(g_pwField, pw);
        g_writing = false;
    }
    SetStatus(InfoText(), kText);
    Repaint();
}

// ============================ actions ==================================================

void Close(const char* why);

// The one host action in the tree: check what can be refused, arm the intent, close the window, and run the game's own Play. No
// hosting rule is authored here (host_start and host_intent own them).
void DoHost() {
    // One intent at a time: a second press while the first is under way would press the game's Play again.
    if (coop::host_intent::CurrentState() != coop::host_intent::State::None) {
        SetStatus(Wide(l10n::T("Already starting...")), kBad);
        return;
    }
    const std::string pw = g_locked ? TF::Text(g_pwField) : std::string();
    if (g_locked && pw.empty()) {
        // A lock with no secret is refused, not announced: the player emptied the box, so they type one or choose Anyone.
        SetStatus(Wide(l10n::T("Type a password, or set Who may join to Anyone.")), kBad);
        return;
    }

    // The name is sanitised and byte-capped at this boundary (it goes to the master and every browser); a blank falls back to the
    // derived name, and a name that is the derived one is stored as the empty row, so it keeps following the nickname.
    std::string name = coop::text::CapUtf8Bytes(coop::text::SanitizeUtf8(TF::Text(g_nameField).data(), TF::Text(g_nameField).size()),
                                                static_cast<size_t>(kNameMaxBytes));
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    name.erase(0, name.find_first_not_of(" \t"));
    const std::string derived = DefaultName();
    const bool isDerived = name.empty() || name == derived;
    if (name.empty()) name = derived;

    // Persisted before the attempt, so the next session opens with the answers as the host left them whether this start succeeds
    // or not. The password is written only when there is one: an unconditional write would let an open host erase the remembered
    // password.
    if (g_locked) cfg::SetValue(::coop::config_registry::rows::net_lobby_password, pw.c_str());
    cfg::SetValue(::coop::config_registry::rows::net_lobby_locked, g_locked ? "1" : "0");
    cfg::SetValue(::coop::config_registry::rows::net_lobby_name, isDerived ? "" : name.c_str());
    cfg::SetValue(::coop::config_registry::rows::net_lobby_listed, g_listed ? "1" : "0");
    cfg::SetValue(::coop::config_registry::rows::net_lobby_hosting, g_direct ? "direct" : "auto");

    // Step 1: what is refused before anything is armed is said here, with Back still there.
    if (const coop::net::Refusal r = coop::host_start::PreArmRefusal(g_direct, g_direct ? g_listed : true); r.code != coop::net::EndReason::None) {
        UE_LOGW("host_session_settings: HOST refused before the arm -- [%s]", coop::net::Describe(r.code).id);
        // A host held back by Online services reads the window's own words, which name the button under them.
        const bool heldBack = r.code == coop::net::EndReason::OnlineServicesOff;
        SetStatus(Widen(heldBack ? ServicesOffLine() : coop::host_notice::CouldNotStartText(r)), kBad);
        return;
    }

    coop::host_intent::Values values;
    values.name     = name;
    values.listed   = g_direct ? g_listed : true;   // an Automatic game is always listed
    values.locked   = g_locked;
    values.password = pw;
    values.direct   = g_direct;
    // The password is never logged: a log line is the easiest place for it to end up in a screenshot.
    UE_LOGI("host_session_settings: HOST -- slot='%s' direct=%d listed=%d locked=%d name='%s'",
            ue_wrap::log::Text(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str(),
            values.direct ? 1 : 0, values.listed ? 1 : 0, values.locked ? 1 : 0, ue_wrap::log::Text(name).c_str());

    // Step 2 and 3: arm the intent (it takes the script gate's hold), close the window, then the game's own Play on the slot
    // screen. A refusal of the arm keeps the window up; a Play that did not stand has dropped its intent itself. The window is
    // closed before the Play, so the game's travel never finds its surface held; a menu that stays (the version panel, a refused
    // Play) is asked for the window again at the next Host.
    std::string why;
    if (!coop::host_intent::Arm(SSS::MainMenuScreen(), values, why)) {
        char text[300];
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), why.c_str());
        SetStatus(Widen(text), kBad);
        return;
    }
    Close("HOST");
    if (!coop::host_intent::Play(why)) {
        char text[300];
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), why.c_str());
        coop::host_notice::Say(text, coop::host_state::HostStatusKind::Failed);
    }
}

// Back closes the window; the Start game screen it stands over is still there, as the player left it.
void OnBack() { Close("BACK"); }

// A password typed while Who may join says Anyone means a password was wanted: the lock goes on with what was typed, so a typed
// secret is never silently dropped.
void OnPasswordChanged(void* /*ctx*/) {
    if (g_writing || !g_surface.valid() || g_locked || TF::Text(g_pwField).empty()) return;
    g_locked = true;
    SetStatus(InfoText(), kText);
    Repaint();
}

// The surface hands Escape and Enter here (the window is modal, so a focused box never sees them). A key that finds a box
// holding the keyboard only ends the typing: the box is blurred and its text stays. With none focused, Escape is Back and
// Enter does nothing: only the Host button hosts.
void OnKey(SF::Key key) {
    if (!g_surface.valid()) return;
    if (coop::dev::hs_drill::WindowKeysOff()) return;   // the drill's red arm: the keys reach nobody
    const bool typing = TF::Focused(g_nameField) || TF::Focused(g_pwField);
    TF::Blur(g_nameField);
    TF::Blur(g_pwField);
    if (typing) return;
    if (key == SF::Key::Back) OnBack();
}

// A level travel or the menu going took the surface: the tree is gone with it, so its handles are all that is left to forget.
void OnReleased() {
    g_surface = SF::Handle{};
    ReleaseScreen();
    g_lastStatus.clear();
    g_haveStatus = false;
    UE_LOGI("host_session_settings: released by the surface");
}

// The buttons' own clicks, caught as Slate raises them (ue_wrap/widget_click): a click is delivered only to the window it
// happened in, so no foreground test is needed. A click acts only while the window is up, since one delivered as it closed
// is stale.
void OnButtonClicked(void* button, void* /*params*/) {
    if (!g_surface.valid()) return;
    if (button == g_backBtn) {
        OnBack();
    } else if (button == g_hostBtn) {
        DoHost();
    } else if (button == g_turnOnBtn) {
        TurnOn();
    } else if (button == g_whoBtn) {
        SetLocked(!g_locked);
    } else if (button == g_hostingBtn) {
        g_direct = !g_direct;
        Repaint();
    } else if (button == g_listedBtn && g_direct) {
        g_listed = !g_listed;
        Repaint();
    }
}

// ============================ lifecycle ================================================

// The answers come back the way the host left them, painted on the window just shown.
void Populate() {
    g_lastStatus.clear();
    g_haveStatus = false;
    g_writing = true;
    const std::string name = cfg::ResolveString(::coop::config_registry::rows::net_lobby_name);
    TF::SetText(g_nameField, name.empty() ? DefaultName() : name);
    TF::SetText(g_pwField, cfg::ResolveString(::coop::config_registry::rows::net_lobby_password));
    g_writing = false;
    g_direct = cfg::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) == "direct";
    g_listed = cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_listed);
    g_locked = false;   // through the mint path below rather than assigned, so an ini with locked=1 and no password gets a secret

    char line[300];
    l10n::Fmt(line, sizeof(line), l10n::T("Save: %s. Friends join with Join a game in the main menu."),
              coop::text::ToUtf8(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str());
    g_infoLine = line;
    SetStatus(InfoText(), kText);
    ShowTurnOn();
    Repaint();
    if (cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_locked)) SetLocked(true);

    UE_LOGI("host_session_settings: shown with locked=%d direct=%d listed=%d", g_locked ? 1 : 0, g_direct ? 1 : 0,
            g_listed ? 1 : 0);
}

// Takes the window down: the boxes let go of the keyboard, the surface hides the tree, and the fields, click rows and handles
// go. The slot page under the window is as the player left it.
void Close(const char* why) {
    if (!g_surface.valid()) return;
    TF::Blur(g_nameField);
    TF::Blur(g_pwField);
    const SF::Handle h = g_surface;
    g_surface = SF::Handle{};
    SF::Hide(h);
    ReleaseScreen();
    g_lastStatus.clear();
    g_haveStatus = false;
    UE_LOGI("host_session_settings: hidden (%s)", why);
}

}  // namespace

// The build's last step before it hands the tree over: every button's click.
bool detail::BindEvents() {
    namespace WC = ue_wrap::widget_click;
    for (void* b : {g_backBtn, g_hostBtn, g_turnOnBtn, g_whoBtn, g_hostingBtn, g_listedBtn})
        if (!WC::BindClicked(b, &OnButtonClicked)) return false;
    return true;
}

// ============================ public API ===============================================

void Init() {
    coop::host_notice::SetWindowSink(&PaintNotice);
    coop::net::online_services::OnChange(&OnServicesChanged);
}

void Open() {
    if (g_surface.valid()) return;   // up, or waiting for its turn on the viewport
    // Nothing opens a dialog while the window is up or about to be: a dialog's openers are all steps of a join, which the bar
    // refuses to start from. One that stands here is a path nobody read, so it is said.
    if (ui::native_dialog::IsOpen())
        UE_LOGE("host_session_settings: a dialog is up as the window opens -- they are not meant to stand together");
    void* const root = BuildScreen();
    if (root) {
        SF::Callbacks cb;
        cb.onKey = &OnKey;
        cb.onReleased = &OnReleased;
        g_surface = SF::Show(root, kZOrder, SF::Input::Modal, cb);
        if (!g_surface.valid()) ReleaseScreen();
    }
    if (!g_surface.valid()) {
        UE_LOGE("host_session_settings: the window could not be %s -- the player pressed the host bar and nothing opened",
                root ? "shown" : "built");
        coop::host_notice::Say(l10n::T("Could not open the Host this game window."), coop::host_state::HostStatusKind::Failed);
        return;
    }
    TF::SetOnChange(g_pwField, &OnPasswordChanged, nullptr);
    Populate();
}

bool IsOpen() { return g_surface.valid() && SF::IsShown(g_surface); }

void* HostButton() { return g_hostBtn; }

void* TurnOnButton() { return g_turnOnBtn; }

std::string ServicesOffLine() {
    return l10n::T("Online services are off, so you can host only an Open port game with Show in the server browser "
                   "unticked. Turn them on here to host any other way.");
}

void* NameBox() { return TF::Box(g_nameField); }

bool NameFocused() { return TF::Focused(g_nameField); }

std::string NameText() { return TF::Text(g_nameField); }

void* HostingButton() { return g_hostingBtn; }

bool OpenPortChosen() { return g_surface.valid() && g_direct; }

void* PortValue() { return g_portText; }

void* StatusText() { return g_status; }

}  // namespace ui::host_session_settings
