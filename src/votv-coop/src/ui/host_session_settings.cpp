// ui/host_session_settings.cpp -- the second hosting window (the header says why it is its own
// window). Built on ui/native_screen's kit, shaped after its two siblings in the same switcher.

#include "ui/host_session_settings.h"

#include "coop/config/config.h"
#include "coop/text/utf8_codec.h"   // the server name is sanitised where it is authored
#include "coop/config/config_registry.h"
#include "coop/net/ice_policy.h"        // the relay setting, for the Open port notice
#include "coop/net/master_slots.h"      // the master this session will be listed on
#include "coop/net/lobby_password.h"    // the password the lock mints
#include "coop/session/host_mode.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "host_session_settings_state.h"  // the state the build half shares
#include "ui/host_session_choices.h"     // the two-row selector these questions share
#include "ui/host_window_native.h"      // step ONE -- what Back returns to
#include "coop/dev/host_window_drill.h"   // the red arm that leaves the clicks unbound
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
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
void* g_pwBlock  = nullptr;   // the label + field + hint, shown only while locked
void* g_pwHint   = nullptr;
void* g_visHint  = nullptr;   // why the choice is fixed, on the modes where it is
void* g_recapWorld = nullptr;
void* g_recapConn  = nullptr;
void* g_recapMaster = nullptr;
// The questions, each a host_session_choices::Selector; `chosen` carries the answer, so there are
// no parallel booleans.
HC::Selector g_who;   // 0 = anyone may join, 1 = a password is required
HC::Selector g_vis;   // 0 = listed in the server browser, 1 = hidden
TF::Field* g_pwField   = nullptr;
TF::Field* g_nameField = nullptr;   // the server name, editable here (see the recap block)
NS::PageOwner g_page("host_session_settings");
int     g_buildAttempts = 0;
bool    g_toldTheUser   = false;

void ReleaseScreen() {
    TF::Release(g_nameField); g_nameField = nullptr;
    TF::Release(g_pwField);   g_pwField   = nullptr;
    // The click, hover and unhover rows of the two buttons and the four selector rows: a row left in the table would keep
    // answering for a widget that died with its menu.
    ue_wrap::widget_click::Unbind(g_backBtn);
    ue_wrap::widget_click::Unbind(g_hostBtn);
    HC::Unbind(g_who);
    HC::Unbind(g_vis);
}
}  // namespace detail

namespace {

using namespace detail;

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace sm = coop::session_manager;
namespace HW = ui::host_window_native;
namespace NK = ui::native_keys;
namespace cfg = coop::config;

using ue_wrap::FLinearColor;

// ---- state (game thread only unless marked) ----
void* g_menu     = nullptr;
void* g_switcher = nullptr;
// Read through these, never off `chosen`: the index-to-meaning mapping lives in one place.
bool IsLocked() { return g_who.chosen == 1; }
bool IsListed() { return g_vis.chosen == 0; }

// What step one decided, carried rather than re-derived: one place in the tree reads the save list
// and the connection rows.
sm::SaveChoice g_choice;
std::string    g_name;
int            g_connMode = 0;


// Whether the tallest cell still fits kWindowH: the layout moves on the lock toggle (the password
// block) and on a fresh showing.
NS::FitProbe g_fit("host_session_settings", kWindowH);

// The connection mode the visibility answer was chosen under; -1 = never, so the first Show()
// derives (see Show()).
int g_visModeWhenChosen = -1;

// Listed by default in both modes. There is no LAN-only mode: one that forced listed=false and
// refused non-private remotes is DIRECT + Hidden, which this selector already expresses
// (coop/session/host_mode.h).

// Can this connection mode's visibility be moved at all? DIRECT only; see kVis.
bool VisibilityIsEditable() { return g_connMode == 1; }

// Both modes start listed, so a per-mode predicate could only ever return true; the default is
// stated where it is used.
constexpr bool kListedByDefault = true;

// The status last written, string and colour (the line turns red on a refusal, so a text-only cache
// would suppress that repaint). Module-level and cleared on the menu-instance edge: a
// function-local static would outlive the UTextBlock it caches for.
std::wstring g_lastStatus;
FLinearColor g_lastStatusColor{};
bool         g_haveStatus = false;
// The hint's cache, the same discipline.
int          g_hintFor = -2;
// Has this opening attempted a host? The status string is global and outlives the action.
bool         g_sawHostAttempt = false;
std::string  g_lastHostStatus;

NK::EscapeEdge g_esc;  // Escape as window messages; a press a field took is skipped (TF::TookEscapePress)

// Cross-thread open intent, the siblings' shape plus a payload; the payload is why there is a
// mutex: an atomic timestamp beside a plain struct orders nothing, and the game thread could read a
// half-written string.
struct PendingOpen {
    sm::SaveChoice choice;
    std::string    name;
    int            connMode = 0;
};
PendingOpen           g_pending;
std::mutex            g_pendingMu;
std::atomic<uint64_t> g_wantOpenMs{0};
constexpr uint64_t kIntentTtlMs = 20000;

// ---- helpers ----

std::wstring Widen(const std::string& s) {
    return coop::text::FromUtf8Lossy(s.data(), s.size());
}

void SetText(void* block, const std::wstring& t, const FLinearColor& col) {
    if (!block) return;
    E::SetWidgetText(block, t.c_str());
    E::SetTextBlockColorDispatch(block, col);
}

// Edge-gated: SetWidgetText is two dispatches plus an FText, and this changes only on a host
// attempt or a refusal.
void SetStatus(const std::wstring& t, const FLinearColor& col) {
    if (!g_status) return;
    if (g_haveStatus && t == g_lastStatus && col.R == g_lastStatusColor.R &&
        col.G == g_lastStatusColor.G && col.B == g_lastStatusColor.B)
        return;
    g_lastStatus = t;
    g_lastStatusColor = col;
    g_haveStatus = true;
    SetText(g_status, t, col);
}

void RepaintChoices() {
    // Both style channels live in host_session_choices::Repaint (selection and hover are
    // independent).
    HC::Repaint(g_who);
    // Collapsed (1), not Hidden (2): collapsed takes no space, so the window closes up around it;
    // hidden would keep a field-sized hole.
    if (g_pwBlock) E::SetWidgetVisibility(g_pwBlock, IsLocked() ? 0 : 1);

    // The visibility rows, dimmed whole when the mode decides them: the selection fill stays (it
    // still states what will happen), the white goes, so the section reads as information rather
    // than a control that ignores clicks.
    const bool visEditable = VisibilityIsEditable();
    g_vis.editable = visEditable;
    HC::Repaint(g_vis);

    // The hint differs by mode: on AUTOMATIC the master hands the joiner the identity the proof is
    // bound to; on OPEN PORT the friend types the host's address and the password into Join by IP.
    // Written on change only (it depends on g_connMode and on the relay setting, which cannot change
    // while this window is open, and this runs on every hover), each hint behind its own null check
    // so one null widget cannot blank the other.
    if ((g_pwHint || g_visHint) && g_hintFor != g_connMode) {
        g_hintFor = g_connMode;
        const bool brokered = (g_connMode == 0);
        if (g_pwHint) SetText(g_pwHint,
                brokered
                    ? Wide(l10n::T("Anyone with this can join. Give it out the way you "
                                   "would give out an invite link."))
                    // The OPEN PORT wording names both values a friend types into Join by IP.
                    : Wide(l10n::T("Anyone with this can join. On this connection type "
                                   "give your friends your address and this password -- "
                                   "they type both into Join by IP.")),
                brokered ? kDim : kAmber);
        // The same edge. It says why the rows are fixed where they are fixed, and stays quiet on
        // OPEN PORT unless the player's own setting is Always use the relay: that setting governs
        // joining, and an open-port game shows the host's address to whoever joins, which a player
        // who chose the relay would otherwise assume it does not.
        if (g_visHint) {
            std::wstring hint;
            if (g_connMode == 0) {
                // Names the control that answers the intent: on this mode the password one
                // row below is what makes a game private.
                hint = Wide(l10n::T("Automatic games are always listed -- the list is how "
                                    "friends find you. Set a password below to keep "
                                    "strangers out."));
            } else if (coop::net::ResolveIcePolicy().relayOnly) {
                hint = Wide(l10n::T("Open port shows your address to the players who join, "
                                    "even with Always use the relay."));
            }
            SetText(g_visHint, hint, kAmber);
        }
    }
}

// Turning the lock on mints a password at once (an empty box at this moment is how "1234" happens),
// but only when the box is empty, so toggling off and on keeps a value the player typed or already
// gave out.
void SetLocked(bool locked) {
    if (locked == IsLocked()) return;
    g_who.chosen = locked ? 1 : 0;
    if (IsLocked() && TF::Text(g_pwField).empty()) {
        const std::string pw = coop::net::lobby_password::Generate();
        if (pw.empty()) {
            // Fail closed: the RNG refused, so the lock stays off; a padlock with no secret is a
            // false promise.
            g_who.chosen = 0;
            SetStatus(Wide(l10n::T("Could not generate a password on this system -- the lock "
                                   "stays off.")),
                      kBad);
            RepaintChoices();
            return;
        }
        TF::SetText(g_pwField, pw);
    }
    g_fit.MarkDirty();   // the password block appears/collapses -> the footer moves
    if (!IsLocked()) TF::Blur(g_pwField);   // a collapsed field must not keep the keyboard
    SetStatus(L"", kText);
    RepaintChoices();
}

// ============================ actions ==================================================

void Hide(const char* why);

// The one host action in the tree; no hosting rule is authored here (session_manager owns them).
void DoHost() {
    g_sawHostAttempt = true;
    const std::string pw = IsLocked() ? TF::Text(g_pwField) : std::string();
    if (IsLocked() && pw.empty()) {
        // A lock with no secret is refused, not announced: the player emptied the box, so they type
        // one or choose "Anyone can join".
        SetStatus(Wide(l10n::T("Type a password, or choose \"Anyone can join\".")), kBad);
        return;
    }

    // Persisted before the attempt, so the next session opens with the lock as the host left it
    // whether this start succeeds or not. The password is written only when there is one: an
    // unconditional write would let an open host erase the remembered password.
    if (IsLocked()) cfg::SetValue(::coop::config_registry::rows::net_lobby_password, pw.c_str());
    cfg::SetValue(::coop::config_registry::rows::net_lobby_locked, IsLocked() ? "1" : "0");

    // The hide gate is stated here, where the value is formed (HostWithSave honours it on DIRECT
    // only). The name comes from the field, never the autofill, sanitised and byte-capped at this
    // boundary (it goes to the master and every browser); a blank falls back to the autofill.
    std::string serverName = coop::text::CapUtf8Bytes(
        coop::text::SanitizeUtf8(TF::Text(g_nameField).data(), TF::Text(g_nameField).size()),
        static_cast<size_t>(kNameMaxBytes));
    while (!serverName.empty() && (serverName.back() == ' ' || serverName.back() == '\t'))
        serverName.pop_back();
    serverName.erase(0, serverName.find_first_not_of(" \t"));
    if (serverName.empty()) serverName = g_name;

    const bool hideFromBrowser = VisibilityIsEditable() && !IsListed();
    const coop::session::HostMode mode{
        g_connMode == 1 ? coop::session::Reachability::Direct
                        : coop::session::Reachability::Brokered,
        !hideFromBrowser};
    coop::net::Refusal refused;
    const bool accepted = sm::HostWithSave(g_choice, serverName, IsLocked(), pw, mode, &refused);
    // The password is never logged: a log line is the easiest place for it to end up in a
    // screenshot.
    UE_LOGI("host_session_settings: HOST %s -- world=%s conn=%d listed=%d locked=%d name='%s'",
            accepted ? "accepted"
                     : refused.code != coop::net::EndReason::None ? "REFUSED (this build starts no session)"
                                                                  : "REFUSED (another action in flight)",
            g_choice.newGame ? "<new game>" : g_choice.slot.c_str(), g_connMode,
            // !hideFromBrowser is the listing: AUTOMATIC never hides, DIRECT hides only by this
            // flag.
            !hideFromBrowser ? 1 : 0,
            IsLocked() ? 1 : 0, serverName.c_str());
    if (!accepted) {
        // The window stays open on a refusal: a screen that closes on failure loses the reason with
        // it.
        if (refused.code != coop::net::EndReason::None) {
            const auto& info = coop::net::Describe(refused.code);
            char failed[512];
            l10n::Fmt(failed, sizeof(failed), l10n::T("Host failed [%1$s]: %2$s"), info.id,
                      l10n::T(info.text));
            SetStatus(Widen(failed), kBad);
            // The same line is on the host status the poll below repaints from; taken as seen, so the
            // poll does not paint it again in the plain colour a frame later.
            g_lastHostStatus = sm::HostStatus();
        } else {
            SetStatus(Wide(l10n::T("Busy -- another host or join is already starting.")), kBad);
        }
        return;
    }
    SetStatus(Wide(l10n::T("Starting...")), kText);
}

// Back returns to step one, not the main menu. Restoring the switcher index alone is not enough:
// the hosting window reconciled itself closed when we took the switcher, and Open() is the one call
// that puts its index and its flag back in agreement.
void BackToHostWindow() {
    Hide("BACK");
    HW::Open();
}

// Enter in a field hosts: the key that ends typing is the one that acts. Only while this window is the one on screen,
// since a callback posted as it closed is stale. Escape in a field only leaves the field (the typing stays): the field
// records that press and the poll skips its release.
void OnFieldSubmit(void* /*ctx*/) {
    if (g_page.Shown()) DoHost();
}

void WireFields() {
    TF::SetOnSubmit(g_nameField, &OnFieldSubmit, nullptr);
    TF::SetOnSubmit(g_pwField, &OnFieldSubmit, nullptr);
}

// ESC goes back on the release of a press that began while the window was live, so a window opening under a held
// Escape never closes on its release. A focused box takes the Escape itself and records that press's id; its
// release is skipped here. A window message, so an Escape pressed in another application never reaches it.
void PollEscape() {
    uint32_t press = 0;
    if (g_esc.Take(press) && !TF::TookEscapePress(press)) BackToHostWindow();
}

// Back's, Host's and the rows' own events, caught as Slate raises them (ue_wrap/widget_click): a click is delivered only
// to the window it happened in, so no foreground test is needed. A click acts only while this screen is the one on
// screen, since one delivered as it closed is stale. A selector the player cannot move holds disabled buttons, which
// raise no click.
struct RowHit {
    HC::Selector* sel;
    int           row;
};

RowHit RowHitOf(void* widget) {
    if (const int r = HC::RowOf(g_who, widget); r >= 0) return {&g_who, r};
    if (const int r = HC::RowOf(g_vis, widget); r >= 0) return {&g_vis, r};
    return {nullptr, -1};
}

void OnButtonClicked(void* button, void* /*params*/) {
    if (!g_page.Shown()) return;
    if (button == g_backBtn) BackToHostWindow();
    else if (button == g_hostBtn) DoHost();
}

void OnRowClicked(void* widget, void* /*params*/) {
    if (!g_page.Shown()) return;
    const RowHit hit = RowHitOf(widget);
    if (hit.sel == &g_who) {
        SetLocked(hit.row == 1);
    } else if (hit.sel == &g_vis) {
        const bool want = (hit.row == 0);
        if (want != IsListed()) { g_vis.chosen = want ? 0 : 1; RepaintChoices(); }
    }
}

// Hover lights the frame and the text of the row under the pointer; no fit reading, a hover is not a layout event.
void OnRowHovered(void* widget, void* /*params*/) {
    const RowHit hit = RowHitOf(widget);
    if (!hit.sel) return;
    hit.sel->hover = hit.row;
    RepaintChoices();
}

void OnRowUnhovered(void* widget, void* /*params*/) {
    const RowHit hit = RowHitOf(widget);
    if (!hit.sel || hit.sel->hover != hit.row) return;
    hit.sel->hover = -1;
    RepaintChoices();
}

// ============================ lifecycle ================================================

// What must be true the moment this screen becomes live, from Show() and from the reconcile that
// revives it. One Escape can close the browser and revive this window, and a stale line would let
// the same press close it too. The content resets stay in Show(): a revive must not wipe a
// half-typed password or the host-failure line.
void BecameLive() {
    g_esc.Reset();
}

// Wait: the switcher's index could not be read and no page is known to return to, so nothing was
// written; the caller keeps its open intent and asks again next tick.
NS::PageOwner::ShowResult Show() {
    const NS::PageOwner::ShowResult result = g_page.Show(g_switcher, g_root != nullptr);
    if (result != NS::PageOwner::ShowResult::Shown) return result;
    g_who.hover = -1;
    g_vis.hover = -1;
    // Re-derived only when the mode moved: a Back to change the connection type resets a
    // listed/hidden choice made under other rules, a Back for any other reason keeps a chosen
    // "Hidden". The reset fails open, and what it opens is an announce with the host's address to a
    // player who believes they chose Hidden.
    if (g_visModeWhenChosen != g_connMode) {
        g_vis.chosen = kListedByDefault ? 0 : 1;
        g_visModeWhenChosen = g_connMode;
    }
    BecameLive();
    g_lastStatus.clear();
    g_sawHostAttempt = false;
    g_lastHostStatus.clear();
    // Reset on every open: BuildScreen's failure paths clear g_root without clearing this, and a
    // rebuild would mint a fresh g_pwHint while the cache still matched g_connMode, leaving the
    // hint blank.
    g_hintFor = -2;
    SetStatus(L"", kText);

    // The autofill, written on every opening, so Back-and-return shows the derived "<nick>'s game"
    // rather than whatever was half-typed before leaving.
    TF::SetText(g_nameField, g_name);
    // One msgid per recap line, the value a %s in it, so a translator can reorder the line.
    char recap[512];
    l10n::Fmt(recap, sizeof(recap), l10n::T("World: %s"),
              g_choice.newGame ? l10n::T("a new game") : g_choice.slot.c_str());
    SetText(g_recapWorld, Widen(recap), kDim);
    l10n::Fmt(recap, sizeof(recap), l10n::T("Hosted with: %s"),
              // Two arms, because there are two modes.
              g_connMode == 1 ? l10n::T("Open port (you forward the port)") : l10n::T("Automatic"));
    SetText(g_recapConn, Widen(recap), kDim);
    // Which master the session is listed on: the tab chosen in the server browser. On AUTOMATIC it
    // is also the relay and the rendezvous; the choice is settled here with everything else, before
    // the announce. The line names it only when it is the player's own (the address is not the
    // player's concern here); the public master is the default and needs no line.
    const coop::net::master_slots::Slot shown = coop::net::master_slots::Selected();
    const bool custom = shown.label == coop::net::master_slots::kCustomLabel;
    if (custom)
        l10n::Fmt(recap, sizeof(recap), l10n::T("Server list: %s"), l10n::Tc("master tab", shown.label.c_str()));
    SetText(g_recapMaster, custom ? Widen(recap) : std::wstring(), kDim);
    E::SetWidgetVisibility(g_recapMaster, custom ? 0 : 1);   // Visible / Collapsed: no blank line

    // The lock and the password come back the way they were left.
    const std::string saved = cfg::ResolveString(::coop::config_registry::rows::net_lobby_password);
    TF::SetText(g_pwField, saved);
    // Through the mint path rather than assigned, so an ini with locked=1 and an empty password
    // still ends up with a real secret.
    g_who.chosen = 0;
    RepaintChoices();
    if (cfg::ResolveFlag(::coop::config_registry::rows::net_lobby_locked)) SetLocked(true);

    UE_LOGI("host_session_settings: shown with locked=%d", IsLocked() ? 1 : 0);
    // A fresh showing lays out again: measured on the next tick, and logged even if unchanged.
    g_fit.Rearm();
    return result;
}

void Hide(const char* why) {
    if (!g_page.Shown()) { g_page.Hide(g_switcher, why); return; }
    TF::Blur(g_pwField);
    g_page.Hide(g_switcher, why);
}

bool Armed() {
    static const bool s = cfg::ResolveFlag(::coop::config_registry::rows::browser_native);
    return s;
}

}  // namespace

// The build's last step before it attaches the screen: the two buttons' clicks and every row's click, hover and unhover.
// The host-window drill's red arm leaves them all unbound, a dev probe's switch on the production path.
bool detail::BindEvents() {
    if (coop::dev::host_window_drill::SettingsBindOff()) {
        UE_LOGW("host_session_settings: the buttons' and rows' events are switched off by host_settings_bind_off");
        return true;
    }
    namespace WC = ue_wrap::widget_click;
    return WC::BindClicked(g_backBtn, &OnButtonClicked) && WC::BindClicked(g_hostBtn, &OnButtonClicked) &&
           HC::Bind(g_who, &OnRowClicked, &OnRowHovered, &OnRowUnhovered) &&
           HC::Bind(g_vis, &OnRowClicked, &OnRowHovered, &OnRowUnhovered);
}

// ============================ public API ===============================================

void Open(const coop::session_manager::SaveChoice& choice, const std::string& serverName,
          int connMode) {
    // The intent carries the decision; re-deriving it would mean this window reading the save list
    // itself.
    {
        std::lock_guard<std::mutex> lk(g_pendingMu);
        g_pending.choice   = choice;
        g_pending.name     = serverName;
        g_pending.connMode = connMode;
    }
    g_wantOpenMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

bool IsOpen() { return g_page.Shown(); }

bool OpenPending() { return g_wantOpenMs.load(std::memory_order_relaxed) != 0; }

void* LockRow()    { return g_who.bg[1]; }
void* BackButton() { return g_backBtn; }
bool  Locked()     { return IsLocked(); }
void* HostButton() { return g_hostBtn; }
void* HiddenRow()  { return g_vis.bg[1]; }
bool  Hidden()     { return !IsListed(); }
bool  HostAttempted() { return g_sawHostAttempt; }
int   ConnMode()   { return g_connMode; }

int PasswordLength() {
    // The field, not the ini row: the self-check proves that clicking the lock put a value in front
    // of the player this session, and a row read would answer yes on a rig whose ini already
    // carried one.
    return static_cast<int>(TF::Text(g_pwField).size());
}

std::optional<bool> MasterLineShown() {
    const std::optional<uint8_t> vis = U::WidgetVisibility(g_recapMaster);
    if (!vis.has_value()) return std::nullopt;
    return *vis == 0;   // ESlateVisibility::Visible, as set above; Collapsed is 1
}

void OnMenuTick(void* menu, void* switcher) {
    if (!Armed() || !menu || !switcher) return;
    g_switcher = switcher;

    if (menu != g_menu) {
        g_menu = menu;
        // Release, not Destroy: the widgets died with the menu instance, so the field unhooks its
        // focus and frees its handle without dispatching RemoveChild into a dead tree.
        ReleaseScreen();
        g_root = nullptr; g_box = nullptr; g_scrim = nullptr; g_status = nullptr;
        g_backBtn = nullptr; g_hostBtn = nullptr;
        g_pwBlock = nullptr; g_pwHint = nullptr;
        g_recapWorld = g_recapConn = g_recapMaster = nullptr;
        HC::ClearWidgets(g_who);
        // The visibility rows die with the same menu instance; a widget missing from this block is
        // a dangling pointer RepaintChoices would dispatch into on the next hover. Anything added
        // to the screen owes a line here.
        HC::ClearWidgets(g_vis);
        g_visHint = nullptr;
        g_page.ForgetMenu(); g_buildAttempts = 0;
        g_lastStatus.clear();   // the widget it cached is gone with the menu
        g_haveStatus = false;
        g_hintFor = -2;
    }

    if (!g_root) {
        // Backed off once hopeless: each attempt is a SwitcherChild walk (ChildCount plus a
        // ClassNameOf per child) and a donor lookup, at ~117 ticks a second, forever, on exactly
        // the path a version migration lands on.
        if (g_toldTheUser) {
            static uint64_t sNextTryMs = 0;
            const uint64_t now = ::GetTickCount64();
            if (now < sNextTryMs) return;
            sNextTryMs = now + 1000;
        }
        if (!BuildScreen(switcher)) {
            if (++g_buildAttempts >= 15) g_toldTheUser = true;
            static bool sSaidSo = false;
            if (!sSaidSo && g_wantOpenMs.load(std::memory_order_relaxed)) {
                sSaidSo = true;
                UE_LOGE("host_session_settings: a Next request is pending but the screen will "
                        "not build (attempt %d) -- the player pressed Next, the hosting window "
                        "closed, and nothing opened", g_buildAttempts);
            }
            return;
        }
        WireFields();
    }

    const uint64_t want = g_wantOpenMs.load(std::memory_order_relaxed);
    if (want) {
        g_wantOpenMs.store(0, std::memory_order_relaxed);
        const uint64_t age = ::GetTickCount64() - want;
        if (age <= kIntentTtlMs) {
            {
                std::lock_guard<std::mutex> lk(g_pendingMu);
                g_choice   = g_pending.choice;
                g_name     = g_pending.name;
                g_connMode = g_pending.connMode;
            }
            // Step one closes first: both screens record the index they replace, so opening on top of
            // a live sibling would make its index ours to restore, and its Back would walk back into
            // us (host_window_native::CloseNow). A close that is held (its read of the switcher
            // failed) keeps the intent, and the whole step runs again next tick; so does a Wait.
            if (HW::CloseNow() || Show() == NS::PageOwner::ShowResult::Wait)
                NS::KeepIntent(g_wantOpenMs, want, uint64_t{0});
        } else {
            UE_LOGW("host_session_settings: an open request expired unconsumed after %llu ms "
                    "-- no main-menu tick arrived to show the window",
                    static_cast<unsigned long long>(age));
        }
    }

    // Reconcile against the live index in both directions: a sibling or the game's ESC path can
    // navigate away (we are closed, whoever did it), and the index can come back to ours (we are
    // live again, whoever restored it). Without the second half a caller handing the switcher back
    // by writing the index gets a window that draws with no hover, no clicks and no Back. The index
    // is only ever ours because someone restored it, so the flag can follow the truth. A failed read
    // of the index is no evidence of a move (see the page owner), and a hide waiting on one takes
    // the whole tick.
    switch (g_page.Tick(g_switcher, g_root != nullptr)) {
    case NS::PageOwner::Step::Closed:
        TF::Blur(g_pwField);
        return;
    case NS::PageOwner::Step::Idle:
    case NS::PageOwner::Step::Held:
        return;
    case NS::PageOwner::Step::Revived:
        BecameLive();
        break;
    case NS::PageOwner::Step::Live:
        break;
    }

    // A no-op unless the layout moved. Locked with AUTOMATIC is the tallest cell.
    g_fit.Tick(g_box, g_hostBtn, IsLocked() ? (g_connMode == 1 ? "locked, direct"
                                                               : "locked, automatic")
                                            : (g_connMode == 1 ? "open, direct"
                                                               : "open, automatic"));
    PollEscape();

    // The host's failure is read here: HostWithSave fails on worker threads long after returning
    // true, its reason goes to session_manager::HostStatus(), and step one's poll sits on a window
    // CloseNow() already hid, so without this the player waits on "Starting..." forever. Gated on
    // change (a mutex, a copy and a UTF-16 conversion) and to this opening's own attempt, so an
    // older line never paints over Show()'s blank.
    if (g_status && g_sawHostAttempt) {
        std::string cur = sm::HostStatus();
        if (cur != g_lastHostStatus) {
            g_lastHostStatus.swap(cur);
            if (!g_lastHostStatus.empty()) SetStatus(Widen(g_lastHostStatus), kText);
        }
    }
}

}  // namespace ui::host_session_settings
