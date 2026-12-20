// ui/host_session_settings.cpp -- the "Host this game" window (the header says what it is). Built on ui/native_screen's kit and
// ui/native_screen_rows, shown as an overlay on the viewport above the game's own slot screen (shaped after the picture list,
// ui/native_screen_picture_list): the menu's switcher stays on the slot page the whole time.

#include "ui/host_session_settings.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/lobby_password.h"    // the password the lock mints
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/session/session_manager.h"   // Nickname: the default session name
#include "coop/text/utf8_codec.h"
#include "host_session_settings_state.h"  // the state the build half shares
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

namespace ui::host_session_settings {

// The state the build half (host_session_settings_build.cpp) writes, shared through
// host_session_settings_state.h. Game thread only.
namespace detail {
void* g_root     = nullptr;
void* g_box      = nullptr;   // the centred window frame (NOT g_root, which is full-screen)
void* g_scrim    = nullptr;
void* g_backBtn  = nullptr;
void* g_hostBtn  = nullptr;
void* g_status   = nullptr;
void* g_whoBtn   = nullptr;
void* g_hostingBtn = nullptr;
void* g_listedBtn  = nullptr;
void* g_listedImage = nullptr;
TF::Field* g_pwField   = nullptr;
TF::Field* g_nameField = nullptr;
ue_wrap::GcPin g_rootPin;
int32_t g_rootIdx   = -1;
bool    g_shown     = false;
int32_t g_openPage  = -1;
int     g_buildAttempts = 0;
bool    g_toldTheUser   = false;

void ReleaseScreen() {
    TF::Release(g_nameField); g_nameField = nullptr;
    TF::Release(g_pwField);   g_pwField   = nullptr;
    // The click rows of the buttons: a row left in the table would keep answering for a widget that died with its menu.
    for (void* b : {g_backBtn, g_hostBtn, g_whoBtn, g_hostingBtn, g_listedBtn}) ue_wrap::widget_click::Unbind(b);
    // The root leaves the viewport only while it is still the object it was (the engine drops a world's viewport widgets itself),
    // and the pin goes either way: a rooted widget would hold its dead menu's whole tree through its outer.
    if (g_rootPin.Held() && ue_wrap::reflection::IsLiveByIndex(g_rootPin.Raw(), g_rootIdx))
        ue_wrap::engine::RemoveWidgetFromViewport(g_rootPin.Raw());
    g_rootPin.Release();
    g_rootIdx = -1;
    g_shown = false;
}
}  // namespace detail

namespace {

using namespace detail;

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace NR = ui::native_screen_rows;
namespace NK = ui::native_keys;
namespace SSS = ue_wrap::save_slots_screen;
namespace cfg = coop::config;


using ue_wrap::FLinearColor;

const FLinearColor kText = NS::Text();
const FLinearColor kBad  = NS::Bad();

// ---- state (game thread only) ----
void* g_menu     = nullptr;

// The three answers, set from the rows when the window shows and by the controls after. Read through these: the mapping of
// control to meaning lives here.
bool g_locked = false;   // Who may join: Anyone (false) / Password
bool g_direct = false;   // Hosted with: Automatic (false) / Open port
bool g_listed = true;    // Show in the server browser, which only an Open port game can choose

// Whether the window is writing a field itself: the password field's change event is then not the player's.
bool g_writing = false;

// The line the window opened with.
std::string g_infoLine;

NS::FitProbe g_fit("host_session_settings", kWindowH);
NK::EscapeEdge g_esc;  // Escape as window messages; a press a field took is skipped (TF::TookEscapePress)

// Cross-frame open request, from the host bar's click: the next main-menu tick shows the window (the page index is read on it).
bool     g_wantOpen = false;
uint64_t g_wantOpenMs = 0;
constexpr uint64_t kIntentTtlMs = 20000;

// ---- helpers ----

std::wstring Widen(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

// The status line last written, string and colour (a refusal turns it red, so a text-only cache would suppress that repaint).
// Cleared on the menu-instance edge: it caches for a UTextBlock that dies with the menu.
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

// The window's whole screen gone: its fields, click rows, pin and place on the viewport (ReleaseScreen) and every handle, so the
// next tick builds fresh. The window may live only while it can be shown on this menu: the pin roots the window's whole tree,
// which through its outer chain would anchor the dead menu's world past the travel.
void ForgetScreen() {
    ReleaseScreen();
    g_root = nullptr; g_box = nullptr; g_scrim = nullptr; g_status = nullptr;
    g_backBtn = nullptr; g_hostBtn = nullptr; g_whoBtn = nullptr; g_hostingBtn = nullptr; g_listedBtn = nullptr;
    g_listedImage = nullptr;
    g_buildAttempts = 0;
    g_wantOpen = false;
    g_lastStatus.clear();   // the widget it cached is gone with the screen
    g_haveStatus = false;
}

// The level travel ends every menu's window at once: it goes at the world change, not at the next menu's first tick, which may
// be a whole session away.
void OnWorldChange() noexcept { ForgetScreen(); }

// The notice sink (host_notice::SetWindowSink): while the window is open an outcome of hosting reads on its status line.
bool PaintNotice(const std::string& text, bool failed) {
    if (!g_shown || !g_status) return false;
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
    SetStatus(Widen(g_infoLine), kText);
    Repaint();
}

// ============================ actions ==================================================

void Hide(const char* why);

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
        SetStatus(Widen(coop::host_notice::CouldNotStartText(r)), kBad);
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
    // screen. A refusal of the arm keeps the window up; a Play that did not stand has dropped its intent itself.
    std::string why;
    if (!coop::host_intent::Arm(SSS::MainMenuScreen(), values, why)) {
        char text[300];
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), why.c_str());
        SetStatus(Widen(text), kBad);
        return;
    }
    Hide("HOST");
    if (!coop::host_intent::Play(why)) {
        char text[300];
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), why.c_str());
        coop::host_notice::Say(text, coop::host_state::HostStatusKind::Failed);
    }
    // The window closed before the Play: it has nothing left to show on this menu, and the game's travel must not find it pinned.
    // A menu that stays (the version panel, a refused Play) builds it again at the next Host.
    ForgetScreen();
}

// Back closes the window; the Start game screen it stands over is still there, as the player left it.
void OnBack() { Hide("BACK"); }

// Enter in a field hosts: the key that ends typing is the one that acts. Only while this window is the one on screen, since a
// callback posted as it closed is stale. Escape in a field only leaves the field (the typing stays): the field records that press
// and the poll skips its release.
void OnFieldSubmit(void* /*ctx*/) {
    if (g_shown) DoHost();
}

// A password typed while Who may join says Anyone means a password was wanted: the lock goes on with what was typed, so a typed
// secret is never silently dropped.
void OnPasswordChanged(void* /*ctx*/) {
    if (g_writing || !g_shown || g_locked || TF::Text(g_pwField).empty()) return;
    g_locked = true;
    SetStatus(Widen(g_infoLine), kText);
    Repaint();
}

void WireFields() {
    TF::SetOnSubmit(g_nameField, &OnFieldSubmit, nullptr);
    TF::SetOnSubmit(g_pwField, &OnFieldSubmit, nullptr);
    TF::SetOnChange(g_pwField, &OnPasswordChanged, nullptr);
}

// ESC goes back on the release of a press that began while the window was live, so a window opening under a held Escape never
// closes on its release. A focused box takes the Escape itself and records that press's id; its release is skipped here. A window
// message, so an Escape pressed in another application never reaches it.
void PollEscape() {
    uint32_t press = 0;
    if (g_esc.Take(press) && !TF::TookEscapePress(press)) OnBack();
}

// The buttons' own clicks, caught as Slate raises them (ue_wrap/widget_click): a click is delivered only to the window it
// happened in, so no foreground test is needed. A click acts only while this screen is the one on screen, since one delivered as
// it closed is stale.
void OnButtonClicked(void* button, void* /*params*/) {
    if (!g_shown) return;
    if (button == g_backBtn) {
        OnBack();
    } else if (button == g_hostBtn) {
        DoHost();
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

enum class ShowResult { Shown, Already, Wait };

// Puts the window up over the page the switcher is on, which is read here and watched afterwards: a page change means the
// player left the screen the window was opened from. Wait: the index could not be read, so nothing was shown; the caller keeps
// its open request and asks again next tick. Already: the window is up, or not built.
ShowResult Show() {
    if (!g_root || g_shown) return ShowResult::Already;
    const std::optional<int32_t> page = NS::ActiveIndex();
    if (!page) {
        static bool sWaitLogged = false;
        if (!sWaitLogged) UE_LOGW("host_session_settings: show waits -- the switcher index could not be read");
        sWaitLogged = true;
        return ShowResult::Wait;
    }
    g_openPage = *page;
    g_shown = true;
    E::SetWidgetVisibility(g_root, 0);   // ESlateVisibility::Visible
    UE_LOGI("host_session_settings: shown over switcher page %d", g_openPage);
    g_esc.Reset();   // a window opening under a held Escape never closes on its release
    g_lastStatus.clear();

    // The answers come back the way the host left them.
    g_writing = true;
    const std::string name = cfg::ResolveString(::coop::config_registry::rows::net_lobby_name);
    TF::SetText(g_nameField, name.empty() ? DefaultName() : name);
    TF::SetText(g_pwField, cfg::ResolveString(::coop::config_registry::rows::net_lobby_password));
    g_writing = false;
    g_direct = cfg::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) == "direct";
    g_listed = cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_listed);
    g_locked = false;   // through the mint path below rather than assigned, so an ini with locked=1 and no password gets a secret

    char line[300];
    l10n::Fmt(line, sizeof(line), l10n::T("Save: %s. Friends join from Multiplayer > Join a game."),
              coop::text::ToUtf8(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str());
    g_infoLine = line;
    SetStatus(Widen(g_infoLine), kText);
    Repaint();
    if (cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_locked)) SetLocked(true);

    UE_LOGI("host_session_settings: shown with locked=%d direct=%d listed=%d", g_locked ? 1 : 0, g_direct ? 1 : 0,
            g_listed ? 1 : 0);
    // A fresh showing lays out again: measured on the next tick, and logged even if unchanged.
    g_fit.Rearm();
    return ShowResult::Shown;
}

// Takes the window down and leaves the switcher where it is: the slot page under it is as the player left it.
void Hide(const char* why) {
    if (!g_shown) return;
    TF::Blur(g_nameField);
    TF::Blur(g_pwField);
    g_shown = false;
    E::SetWidgetVisibility(g_root, 1);   // ESlateVisibility::Collapsed
    UE_LOGI("host_session_settings: hidden (%s)", why);
}

}  // namespace

// The build's last step before it attaches the screen: every button's click.
bool detail::BindEvents() {
    namespace WC = ue_wrap::widget_click;
    for (void* b : {g_backBtn, g_hostBtn, g_whoBtn, g_hostingBtn, g_listedBtn})
        if (!WC::BindClicked(b, &OnButtonClicked)) return false;
    return true;
}

// ============================ public API ===============================================

void Open() {
    g_wantOpen = true;
    g_wantOpenMs = ::GetTickCount64();
}

bool IsOpen() { return g_shown; }

void OnMenuGone() {
    ForgetScreen();
    g_menu = nullptr;
}

void* HostButton() { return g_hostBtn; }

void OnMenuTick(void* menu, void* switcher) {
    if (!menu || !switcher) return;

    static bool sWired = false;
    if (!sWired) {
        sWired = true;
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        coop::host_notice::SetWindowSink(&PaintNotice);
    }

    if (menu != g_menu) {
        g_menu = menu;
        // Release, not Destroy: the widgets died with the menu instance, so the field unhooks its focus and frees its handle
        // without dispatching RemoveChild into a dead tree.
        ForgetScreen();
    }

    if (!g_root) {
        // Backed off once hopeless: each attempt is a SwitcherChild walk (ChildCount plus a ClassNameOf per child) and a donor
        // lookup, at ~117 ticks a second, forever, on exactly the path a version migration lands on.
        if (g_toldTheUser) {
            static uint64_t sNextTryMs = 0;
            const uint64_t now = ::GetTickCount64();
            if (now < sNextTryMs) return;
            sNextTryMs = now + 1000;
        }
        if (!BuildScreen(switcher)) {
            if (++g_buildAttempts >= 15) g_toldTheUser = true;
            static bool sSaidSo = false;
            if (!sSaidSo && g_wantOpen) {
                sSaidSo = true;
                UE_LOGE("host_session_settings: a Host request is pending but the screen will not build (attempt %d) -- the player "
                        "pressed the host bar and nothing opened", g_buildAttempts);
            }
            return;
        }
        WireFields();
    }

    if (g_wantOpen) {
        const uint64_t age = ::GetTickCount64() - g_wantOpenMs;
        if (age > kIntentTtlMs) {
            g_wantOpen = false;
            UE_LOGW("host_session_settings: an open request expired unconsumed after %llu ms -- no main-menu tick arrived to show "
                    "the window", static_cast<unsigned long long>(age));
        } else if (Show() != ShowResult::Wait) {
            g_wantOpen = false;   // a Wait keeps the request, and the whole step runs again next tick
        }
    }

    if (!g_shown) return;
    // The switcher moved off the page the window was opened over (the game's own ESC path, a sibling screen): the screen the
    // window stood on is gone, so the window goes. A failed read of the index is no evidence of a move.
    if (const std::optional<int32_t> page = NS::ActiveIndex(); page && *page != g_openPage) {
        Hide("the page moved");
        return;
    }

    // A no-op unless the layout moved.
    g_fit.Tick(g_box, g_hostBtn, g_direct ? "direct" : "automatic");
    PollEscape();
}

}  // namespace ui::host_session_settings
