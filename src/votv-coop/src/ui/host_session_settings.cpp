// ui/host_session_settings.cpp -- the "Host this game" window (the header says what it is). Built on ui/native_window_frame (the
// dialogs' window) and ui/native_screen_rows, shown through ui/native_surface as a modal over the game's own slot screen: the
// menu's switcher stays on the slot page the whole time, and the window is built when the host bar's click opens it.

#include "ui/host_session_settings.h"

#include "coop/comms/chat_words.h"      // a chat preset's name
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"  // a rule's value in words
#include "coop/dev/hs_drill.h"          // the drill's red-arm seam
#include "coop/dev/turn_on_drill.h"     // and the Turn on drill's
#include "coop/net/ice_policy.h"        // whether the connection is the relay alone
#include "coop/net/lobby_announcer.h"   // whether the chosen server list gives join codes
#include "coop/net/lobby_password.h"    // what a password box asks
#include "coop/net/master_slots.h"      // whether Master server and relay hold the chosen server list back
#include "coop/net/online_services.h"   // and the change of that switch
#include "coop/net/protocol.h"          // kDefaultPort, for the drill's red
#include "coop/permissions/grants_core.h"   // who the cheat row gives cheats to
#include "coop/server_profile/chat_choice.h"
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/text/utf8_codec.h"
#include "host_session_settings_state.h"  // the state the build half shares
#include "ui/mod_settings/mod_settings.h"   // the Co-op rules section's rows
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
#include "ue_wrap/engine/widget_focus.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ui::host_session_settings {

// The state the build half (host_session_settings_build.cpp) writes, shared through
// host_session_settings_state.h. Game thread only.
namespace detail {
void* g_backBtn  = nullptr;
void* g_hostBtn  = nullptr;
void* g_turnOnBtn = nullptr;
void* g_status   = nullptr;
void* g_rules    = nullptr;
void* g_saveLine = nullptr;
void* g_profileLine = nullptr;
void* g_listedBtn  = nullptr;
void* g_listedImage = nullptr;
void* g_limitCombo = nullptr;
void* g_typeCombo  = nullptr;
bool  g_direct = false;
std::string g_limit;
std::vector<std::string> g_limitTokens;
TF::Field* g_pwField   = nullptr;
TF::Field* g_nameField = nullptr;

void ReleaseScreen() {
    TF::Release(g_nameField); g_nameField = nullptr;
    TF::Release(g_pwField);   g_pwField   = nullptr;
    // The click and choice rows: a row left in the table would keep answering for a widget that is gone.
    for (void* b : {g_backBtn, g_hostBtn, g_turnOnBtn, g_listedBtn, g_limitCombo, g_typeCombo}) ue_wrap::widget_click::Unbind(b);
    g_backBtn = nullptr; g_hostBtn = nullptr; g_turnOnBtn = nullptr;
    g_listedBtn = nullptr;
    g_listedImage = nullptr;
    g_limitCombo = nullptr;
    g_typeCombo = nullptr;
    g_status = nullptr;
    g_rules = nullptr;
    g_saveLine = nullptr;
    g_profileLine = nullptr;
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
namespace CR  = coop::config_registry;
namespace G   = coop::permissions::grants;


using ue_wrap::FLinearColor;

const FLinearColor kText = NS::Text();
const FLinearColor kBad  = NS::Bad();

// ---- state (game thread only) ----

// The window's place on the viewport: valid from the open until it is closed or the surface released it.
SF::Handle g_surface;

// Show in the server browser, as the tick stands.
bool g_listed = true;

// Whether net.ice asks for the relay alone, and the amber lines under the status text: both read at each opening, since nothing
// changes them while the modal window stands.
bool        g_relayOnly = false;
std::string g_amber;

// Whether the window is writing a field itself: the password field's change event is then not the player's. A drop-down is set
// only while the window is built, before its choice is bound.
bool g_writing = false;

// What the last Turn on press had to say (a catalogue msgid, null for nothing), kept while the window stands: the line under
// the answers carries it, since the switch's change repaints that line after the press.
const char* g_turnOnSaid = nullptr;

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

// Whether Master server and relay hold the chosen server list back: only an unlisted port forwarding game starts then (host_start).
bool HeldBack() { return coop::net::master_slots::ServicesOffFor(coop::net::master_slots::Selected().url); }

// The password as the answers read it.
std::string Password() { return coop::net::lobby_password::FromBox(TF::Text(g_pwField)); }

// The row's default in the spelling ResolvedText gives a value.
std::string DefaultRaw(const CR::Row& r) {
    switch (r.kind) {
        case CR::Kind::Flag:  return r.defB ? "1" : "0";
        case CR::Kind::Int:   return std::to_string(r.defI);
        case CR::Kind::Float: return std::to_string(r.defF);
        default:              return r.defS ? r.defS : "";
    }
}

// Adds one changed rule, its name and its word, to the list.
void AddRule(std::string& list, const char* label, const std::string& value) {
    char one[512];
    l10n::Fmt(one, sizeof(one), l10n::T("%1$s: %2$s"), label, value.c_str());
    if (!list.empty()) list += "; ";
    list += one;
}

// The longest word a rule's row takes, for the amber lines at their longest.
std::string LongestWords(const CR::Row* row) {
    std::vector<cfg::setting_words::Choice> choices;
    if (row->kind == CR::Kind::Flag)
        choices = {{"1", cfg::setting_words::Words(row, "1")}, {"0", cfg::setting_words::Words(row, "0")}};
    else
        cfg::setting_words::Choices(row, cfg::EffectiveText(*row), choices);
    std::string longest;
    for (const cfg::setting_words::Choice& c : choices)
        if (c.label.size() > longest.size()) longest = c.label;
    return longest;
}

// The longest name a chat preset takes.
const char* LongestPreset() {
    using coop::chat_channels::Preset;
    const char* longest = "";
    for (int i = 0; i <= static_cast<int>(Preset::Own); ++i) {
        const char* const name = coop::chat_words::PresetName(static_cast<Preset>(i));
        if (std::strlen(name) > std::strlen(longest)) longest = name;
    }
    return longest;
}

// The amber lines under the status text: whether cheats are on and for whom, then the Co-op rules the host changed from their
// defaults, by their Settings names and words. `longest` (a drill's): as if cheats were on and every rule changed, each line
// and word the longest it takes.
std::string AmberLines(bool longest) {
    std::string out;
    if (longest || cfg::ResolveFlag(::coop::config_registry::rows::net_cheats)) {
        std::string token;
        const bool read = cfg::ResolveFailClosed(::coop::config_registry::rows::net_allow_player_cheats, token) ==
                          cfg::FailClosedRead::Value;
        const G::CheatRow who = longest ? G::CheatRow::ByMode : read ? G::CheatRowOfToken(token) : G::CheatRow::No;
        out = who == G::CheatRow::Yes ? l10n::T("Cheats are on: for you and the players.")
              : who == G::CheatRow::ByMode
                    ? l10n::T("Cheats are on: for you and for the players you allow them; the others get only the Sandbox menu, in "
                              "Sandbox games.")
                    : l10n::T("Cheats are on: for you and for the players you allow them.");
    }

    std::string changed;
    for (const CR::Row* row : ui::mod_settings::CoopRuleRows()) {
        // The line above speaks of the two cheat rows.
        if (row == ::coop::config_registry::rows::net_cheats.row ||
            row == ::coop::config_registry::rows::net_allow_player_cheats.row)
            continue;
        const char* const label = CR::RowLabel(row);
        if (!label) continue;
        const std::string value = cfg::ResolvedText(*row, cfg::EffectiveText(*row));
        if (longest)
            AddRule(changed, l10n::T(label), LongestWords(row));
        else if (value != cfg::ResolvedText(*row, DefaultRaw(*row)))
            AddRule(changed, l10n::T(label), cfg::setting_words::Words(row, value));
    }
    // The chat preset is kept with the hosted server, not in a row.
    const coop::chat_channels::Preset preset = coop::chat_choice::Read().preset;
    if (longest || preset != coop::chat_channels::Preset::OneForEveryone)
        AddRule(changed, l10n::Tc("settings row", "Chat"), longest ? LongestPreset() : coop::chat_words::PresetName(preset));
    if (!changed.empty()) {
        char line[2048];
        l10n::Fmt(line, sizeof(line), l10n::T("Changed rules: %s"), changed.c_str());
        if (!out.empty()) out += "\n";
        out += line;
    }
    return out;
}

// Who can join the game these answers make, and how, in the words of the player who is about to host it, and how the chosen
// connection is set up.
std::string WhoCanJoin() {
    const std::string list = coop::net::master_slots::Selected().url;
    std::string line = WhoCanJoinText(g_listed, !Password().empty(), HeldBack(), coop::net::lobby::CodesAllowedFor(list));
    if (line != ServicesOffLine()) {
        line += "\n";
        line += ConnectionHint(g_direct);
    }
    if (g_turnOnSaid && coop::net::online_services::On()) {
        line += "\n";
        line += l10n::T(g_turnOnSaid);
    }
    return line;
}

void ShowWhoCanJoin() { SetStatus(Widen(WhoCanJoin()), kText); }

// The Turn on button stands only while the switch holds the list back.
void ShowTurnOn() {
    if (!WF::SetButtonShown(g_turnOnBtn, HeldBack()))
        UE_LOGW("host_session_settings: the Turn on button could not be shown or hidden");
}

// The Master server and relay switch changed while the window stands: who can join changes with it.
void OnServicesChanged() {
    if (!g_surface.valid()) return;
    ShowTurnOn();
    ShowWhoCanJoin();
}

// The Turn on press writes the switch on; the change itself arrives at OnServicesChanged, and what the press said is kept
// for the line that change repaints. A press that failed stays red: no change follows it.
void TurnOn() {
    const char* const said = ui::services_turn_on::Press();
    g_turnOnSaid = coop::dev::turn_on_drill::NoteLost() ? nullptr : said;   // the drill's red keeps nothing
    if (said) SetStatus(Wide(l10n::T(said)), kBad);
}

// The notice sink (host_notice::SetWindowSink): while the window is open an outcome of hosting reads on its status line.
bool PaintNotice(const std::string& text, bool failed) {
    if (!IsOpen() || !g_status) return false;
    SetStatus(Widen(text), failed ? kBad : kText);
    return true;
}

// ============================ actions ==================================================

void Close(const char* why);

// What a press of Host says when the game did not start loading the save. The reason is the mod's own English, for the log.
const char* DidNotLoadText() {
    return l10n::T("Could not start multiplayer: the game did not start loading this save. Try again; if that does not help, "
                   "restart the game.");
}

// The one host action in the tree: check what can be refused, arm the intent, close the window, and run the game's own Play. No
// hosting rule is authored here (host_start and host_intent own them).
void DoHost() {
    // One intent at a time: a second press while the first is under way would press the game's Play again.
    if (coop::host_intent::CurrentState() != coop::host_intent::State::None) {
        SetStatus(Wide(l10n::T("Already starting...")), kBad);
        return;
    }
    // A password in the box is asked of everyone; an empty box, or one holding only blanks, asks nobody.
    const std::string pw = Password();

    // The name is sanitised and byte-capped at this boundary (it goes to the master and every browser); a blank falls back to the
    // derived name, and a name that is the derived one is stored as the empty row, so it keeps following the nickname.
    std::string name = coop::text::CapUtf8Bytes(coop::text::SanitizeUtf8(TF::Text(g_nameField).data(), TF::Text(g_nameField).size()),
                                                static_cast<size_t>(kNameMaxBytes));
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    name.erase(0, name.find_first_not_of(" \t"));
    const std::string derived = coop::host_start::DerivedName();
    const bool isDerived = name.empty() || name == derived;
    if (name.empty()) name = derived;

    // This window's own answers, persisted before the attempt: the next session opens with them as the host left them whether this
    // start succeeds or not. The connection type and the player limit are Settings rows too, so a refused start leaves them.
    cfg::SetValue(::coop::config_registry::rows::net_lobby_password, pw.c_str());
    cfg::SetValue(::coop::config_registry::rows::net_lobby_name, isDerived ? "" : name.c_str());
    cfg::SetValue(::coop::config_registry::rows::net_lobby_listed, g_listed ? "1" : "0");

    // Step 1: what is refused before anything is armed is said here, with Back still there.
    if (const coop::net::Refusal r = coop::host_start::PreArmRefusal(g_direct, g_listed); r.code != coop::net::EndReason::None) {
        UE_LOGW("host_session_settings: HOST refused before the arm -- %s", coop::host_notice::RefusalForLog(r).c_str());
        // A host held back by Master server and relay reads the window's own words, which name the button under them.
        const bool heldBack = r.code == coop::net::EndReason::OnlineServicesOff;
        SetStatus(Widen(heldBack ? ServicesOffLine() : coop::host_notice::CouldNotStartText(r)), kBad);
        return;
    }
    cfg::SetValue(::coop::config_registry::rows::net_lobby_hosting, g_direct ? "direct" : "auto");
    cfg::SetServerRow(::coop::config_registry::rows::net_max_players.row, g_limit.c_str());

    coop::host_intent::Values values;
    values.name     = name;
    values.listed   = g_listed;
    values.password = pw;
    values.direct   = g_direct;
    // The password is never logged: a log line is the easiest place for it to end up in a screenshot.
    UE_LOGI("host_session_settings: HOST -- slot='%s' direct=%d listed=%d password=%d name='%s'",
            ue_wrap::log::Text(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str(),
            values.direct ? 1 : 0, values.listed ? 1 : 0, pw.empty() ? 0 : 1, ue_wrap::log::Text(name).c_str());

    // Step 2 and 3: arm the intent (it takes the script gate's hold), close the window, then the game's own Play on the slot
    // screen. A refusal of the arm keeps the window up; a Play that did not stand has dropped its intent itself. The window is
    // closed before the Play, so the game's travel never finds its surface held; a menu that stays (the version panel, a refused
    // Play) is asked for the window again at the next Host.
    std::string why;
    if (!coop::host_intent::Arm(SSS::MainMenuScreen(), values, why)) {
        UE_LOGW("host_session_settings: the arm was refused: %s", why.c_str());
        SetStatus(Wide(DidNotLoadText()), kBad);
        return;
    }
    Close("HOST");
    if (!coop::host_intent::Play(why)) {
        UE_LOGW("host_session_settings: the Play did not stand: %s", why.c_str());
        coop::host_notice::Say(DidNotLoadText(), coop::host_state::HostStatusKind::Failed);
    }
}

// Back closes the window; the Start game screen it stands over is still there, as the player left it.
void OnBack() { Close("BACK"); }

// The password typed or emptied changes who can join.
void OnPasswordChanged(void* /*ctx*/) {
    if (!g_writing && g_surface.valid()) ShowWhoCanJoin();
}

// The drop-down whose list is down, null when none is.
void* OpenCombo() {
    for (void* c : {g_limitCombo, g_typeCombo})
        if (NR::ComboOpen(c)) return c;
    return nullptr;
}

// Asked of each Enter the window would take: with a list down, Slate has it and closes the list, the value
// kept: an option is picked by a click.
bool EnterStaysWithSlate() { return g_surface.valid() && OpenCombo() != nullptr; }

// The surface hands Escape and Enter here (the window is modal, so a focused box never sees them). With a drop-down's list
// down, a popup of Slate's own, Escape only takes the list down: Slate closes a menu that loses the keyboard, so the keyboard
// goes back to the drop-down. A key that finds a box holding the keyboard only ends the typing: the box is blurred and its
// text stays. With none focused, Escape is Back and Enter does nothing: only the Host button hosts.
void OnKey(SF::Key key) {
    if (!g_surface.valid()) return;
    if (coop::dev::hs_drill::WindowKeysOff()) return;   // the drill's red arm: the keys reach nobody
    if (void* const combo = coop::dev::hs_drill::ListKeysOff() ? nullptr : OpenCombo()) {
        if (key == SF::Key::Back) ue_wrap::umg::SetUserFocus(combo);
        return;
    }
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
    g_turnOnSaid = nullptr;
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
    } else if (button == g_listedBtn) {
        g_listed = !g_listed;
        NR::SetCheck(g_listedImage, g_listed);
        ShowWhoCanJoin();
    }
}

// A drop-down's choice, caught as Slate raises it: only the window changes, and the settings are written at Host.
void OnChoice(void* combo, void* /*params*/) {
    if (coop::dev::hs_drill::ComboDeaf()) return;   // the red arm of the drill's drop-down leg
    if (!g_surface.valid()) return;
    const int i = NR::ComboChoice(combo);
    if (combo == g_limitCombo) {
        if (i < 0 || static_cast<size_t>(i) >= g_limitTokens.size()) return;
        g_limit = g_limitTokens[static_cast<size_t>(i)];
    } else if (combo == g_typeCombo) {
        if (i != 0 && i != 1) return;
        g_direct = i == 1;
    } else {
        return;
    }
    ShowWhoCanJoin();
    ShowTurnOn();
}

// ============================ lifecycle ================================================

// The amber lines, standing only while they have something to say.
void ShowRules() {
    E::SetWidgetText(g_rules, Widen(g_amber).c_str());
    E::SetWidgetVisibility(g_rules, g_amber.empty() ? 1 : 0);
}

// The answers come back the way the host left them, painted on the window just shown.
void Populate() {
    g_lastStatus.clear();
    g_haveStatus = false;
    g_writing = true;
    const std::string name = cfg::ResolveString(::coop::config_registry::rows::net_lobby_name);
    TF::SetText(g_nameField, name.empty() ? coop::host_start::DerivedName() : name);
    TF::SetText(g_pwField, cfg::ResolveString(::coop::config_registry::rows::net_lobby_password));
    g_writing = false;
    g_listed = cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_listed);
    NR::SetCheck(g_listedImage, g_listed);
    ShowWhoCanJoin();
    ShowRules();
    ShowTurnOn();

    UE_LOGI("host_session_settings: shown with password=%d direct=%d listed=%d limit=%s", Password().empty() ? 0 : 1,
            g_direct ? 1 : 0, g_listed ? 1 : 0, g_limit.c_str());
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
    g_turnOnSaid = nullptr;
    UE_LOGI("host_session_settings: hidden (%s)", why);
}

}  // namespace

// The build's last step before it hands the tree over: every button's click and every drop-down's choice.
bool detail::BindEvents() {
    namespace WC = ue_wrap::widget_click;
    for (void* b : {g_backBtn, g_hostBtn, g_turnOnBtn, g_listedBtn})
        if (!WC::BindClicked(b, &OnButtonClicked)) return false;
    for (void* c : {g_limitCombo, g_typeCombo})
        if (!WC::BindDelegate(c, L"OnSelectionChanged", &OnChoice)) return false;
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
    // The window opens on the stored settings; its drop-downs change its own copies, written at Host.
    g_direct = cfg::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) == "direct";
    g_limit = cfg::ResolveEnum(::coop::config_registry::rows::net_max_players);
    g_relayOnly = coop::net::ResolveIcePolicy().relayOnly;
    g_amber = AmberLines(false);
    void* const root = BuildScreen();
    if (root) {
        SF::Callbacks cb;
        cb.onKey = &OnKey;
        cb.enterPasses = &EnterStaysWithSlate;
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

void* BackButton() { return g_backBtn; }

std::string PickedLimit() { return g_limit; }

std::string ServicesOffLine() {
    if (g_direct)
        return l10n::T("Master server and relay are off, so this game cannot be in the server browser. Turn them on here, or "
                       "untick Show in the server browser; friends then join with Join by IP.");
    return l10n::T("Master server and relay are off, so this game cannot start. Turn them on here, or choose Port forwarding "
                   "(UDP) and untick Show in the server browser; friends then join with Join by IP.");
}

std::string ConnectionHint(bool direct) {
    if (!direct)
        return g_relayOnly ? l10n::T("No port to open. Friends connect through the relay, so they never see your IP.")
                           : l10n::T("Want it to just work? Leave NAT traversal: no port to open. The mod connects you "
                                     "directly, or through the relay when that fails.");
    // The drill's red arm names the default port whatever net.port says.
    const uint16_t listen = coop::dev::hs_drill::PortRowFixed() ? coop::net::kDefaultPort : coop::host_start::PlayerListenPort();
    char text[400];
    l10n::Fmt(text, sizeof(text),
              l10n::T("Port forwarding is for those who set up their router themselves. Forward UDP port %u to this PC, and "
                      "friends join by your IP."),
              static_cast<unsigned>(listen));
    return text;
}

std::string WhoCanJoinText(bool listed, bool password, bool servicesOff, bool codes) {
    if (servicesOff && !(g_direct && !listed)) return ServicesOffLine();
    if (listed)
        return password ? l10n::T("Everyone sees this game in the server list, by its name. Only players who know the password can "
                                  "join.")
                        : l10n::T("Anyone can find this game in the server list and join it. To let only friends in, set a password.");
    if (servicesOff)
        return password ? l10n::T("Master server and relay are off, so there is no join code. Friends join with Join by IP, by "
                                  "your IP, and need the password.")
                        : l10n::T("Master server and relay are off, so there is no join code. Friends join with Join by IP, by "
                                  "your IP.");
    if (!codes)
        return g_direct ? l10n::T("This server list is not on a secure connection, so there is no join code. Friends join with Join "
                                  "by IP, by your IP, and the password if you set one.")
                        : l10n::T("This server list is not on a secure connection, so there is no join code and nobody could find this "
                                  "game. Tick Show in the server browser.");
    return password ? l10n::T("Friends join with the join code and the password. The code is in the pause menu, under Players.")
                    : l10n::T("Friends join with the join code. You will find it in the pause menu, under Players.");
}

void* NameBox() { return TF::Box(g_nameField); }

bool NameFocused() { return TF::Focused(g_nameField); }

std::string NameText() { return TF::Text(g_nameField); }

void* PasswordBox() { return TF::Box(g_pwField); }

bool PasswordFocused() { return TF::Focused(g_pwField); }

std::string PasswordText() { return TF::Text(g_pwField); }

void* ListedButton() { return g_listedBtn; }

void* LimitCombo() { return g_limitCombo; }

void* TypeCombo() { return g_typeCombo; }

bool OpenPortGame() { return g_surface.valid() && g_direct; }

std::string LongestRules() { return AmberLines(true); }

void ShowRulesText(const std::string& text) {
    g_amber = text;
    ShowRules();
}

void* StatusText() { return g_status; }

void* RulesText() { return g_rules; }

void* SaveLineText() { return g_saveLine; }

void* ProfileLineText() { return g_profileLine; }

}  // namespace ui::host_session_settings
