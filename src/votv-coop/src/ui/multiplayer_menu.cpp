// ui/multiplayer_menu.cpp -- see ui/multiplayer_menu.h. Injects the Join a game button above NEW GAME in the game's main menu
// (widget_click catches its click and opens the server browser), and adopts the main menu's Start game screen for the host
// bar (ui/host_bar). It runs from a POST observer on the menu's Tick (self is the menu), with property offsets for the field
// reads and the pause flag to target the main menu. The button is built by the engine wrapper's canvas inject; this file owns
// the feature: which menu, where, and what a click does. The menu tick also drives the native sub-screens, the version label
// and the thanks roll. The row multiplayer_menu_off hides the Join a game line and nothing else.

#include "ui/multiplayer_menu.h"

#include "coop/config/config.h"
#include "coop/game_build/game_build.h"
#include "coop/net/master_slots.h"      // Reason -- the line shown while the chosen slot is off with the switch
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"  // LatestVersionLine, DisplayVersion
#include "coop/text/utf8_codec.h"
#include "coop/thanks/thanks_list.h"
#include "l10n/l10n.h"
#include "coop/dev/browser_state_drill.h"
#include "coop/dev/mod_settings_drill.h"
#include "coop/dev/menu_key_drill.h"
#include "coop/dev/multiplayer_click_drill.h"
#include "ui/server_browser_surface.h"  // WHICH browser this session uses
#include "ui/native_screen.h"   // Begin/EndMenuTick -- one index read per menu tick
#include "ui/browser_input_screens.h"
#include "ui/host_bar.h"
#include "ui/host_session_settings.h"
#include "ui/pause_menu_state.h"
#include "ui/server_browser_native.h"
#include "ui/thanks_roll.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/widget_state.h"   // the button's live visibility, for the browser-state drill
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::multiplayer_menu {

subscription::SubscriberList<void*> pauseFrame{"multiplayer_menu pause frame"};
subscription::SubscriberList<void*> mainFrame{"multiplayer_menu main frame"};

namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace E = ue_wrap::engine;
namespace prof = ue_wrap::profile;

namespace {

ue_wrap::class_ready::Group* g_group = nullptr;
void* g_tickFn = nullptr;               // the Tick UFunction the observer is registered on: what the unregister names

// Resolved once at install; the class, the function and the field offsets never move. The Tick row and the
// isPause bit are the engine wrapper's (ue_wrap/engine/ui_menu).
int32_t g_buttonStartOff = -1;          // ui_menu_C -> button_start (UButton*, NEW GAME)
int32_t g_txtVersionOff = -1;           // ui_menu_C -> txt_version (UTextBlock*, the version label)
int32_t g_switcherOff = -1;             // ui_menu_C -> switcher_widgets, the sub-screen layer the native screens join

// One injected button, game thread only: touched solely in the Tick observer. The widget is a cached reference rather than a
// raw pointer: it is freed with its menu instance for the whole play session and probed per menu tick on the return to the
// menu, and a bare liveness deref there is the first-chance fault a co-resident crash reporter pops as a crash.
struct MenuButton {
    ue_wrap::CachedObjRef ref;
    void* builtIn = nullptr;        // the menu instance it was built in, bound or not (compared, never deref'd)
    void* boundIn = nullptr;        // the menu instance it is in place AND bound in (compared, never deref'd)
    uint8_t shown = 0;              // edge-tracking, the ESlateVisibility last applied: 0 Visible, 1 Collapsed, 3 HitTestInvisible
    bool Placed(void* menu) const { return menu == boundIn && ref.Alive(); }
    void Forget() { ref.Reset(); builtIn = boundIn = nullptr; shown = 0; }
};
MenuButton g_join;                  // "Join a game": opens the browser
uint64_t g_lastInjectMs = 0;            // throttle inject attempts on failure / self-heal
bool g_lineHidden = false;              // multiplayer_menu_off, as the row last told it (game thread)
void* g_passMenu = nullptr;             // the main menu the line's pass last ran on (compared, never deref'd)
uint32_t g_passes = 0;                  // the main-menu ticks that have run that pass

// The native version label, game thread only: a text block injected as a sibling of the game's
// own version label, so the coop line sits among the game's build labels and shows and hides
// with the menu. Driven from the session manager's latest-version line.
ue_wrap::CachedObjRef g_versionText;    // our injected UTextBlock
void* g_versionMenu = nullptr;          // the menu instance we injected it into
// The label's normal colour, white as the game's own build labels beside it; amber while an update
// is available.
constexpr ue_wrap::FLinearColor kVersionWhite{1.f, 1.f, 1.f, 1.f};
// The second line, shown while online services are off: a text block injected the same way, only once there is
// something to say, then edge-applied (its text and its visibility change only when the switch does).
ue_wrap::CachedObjRef g_offText;
void* g_offMenu = nullptr;              // the menu instance it was injected into
void* g_offFailedMenu = nullptr;        // the menu instance whose inject failed: not tried again until the menu is another
bool g_offShown = false;                // true while the block carries the line, false while it is empty and collapsed
constexpr ue_wrap::FLinearColor kOffDim{0.6f, 0.6f, 0.6f, 1.f};
std::string g_versionLastLine;          // last string pushed to the block (edge-apply SetText)
bool g_versionLastOutdated = false;     // last colour state pushed (edge-apply SetColor)
uint64_t g_lastMainTickMs = 0;          // the main-menu tick timestamp
// The client loading state: the menu instance and the hidden state last applied for a join in
// progress. Edge-applied, so the visibility and opacity calls run only on a change. The menu
// pointer is compared, never dereferenced, so a destroyed menu is safe.
void* g_menuFadeMenu = nullptr;
bool  g_menuFadeHidden = false;

inline void* ReadPtr(void* base, int32_t off) {
    return (base && off >= 0) ? *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(base) + off)
                              : nullptr;
}

// The buttons' own clicks, caught by ue_wrap::widget_click as the engine completes them: Slate delivers one only to the
// window it happened in, so no foreground test is needed. Which browser Join opens is not decided here: the browser surface
// is the one owner of that question, since the recovery paths in the session runtime ask it too. The menu is hidden while a
// join is in progress, so a click then is refused.
void OnJoinClicked(void* /*button*/, void* /*params*/) {
    if (ui::server_browser_surface::IsOpen() || coop::join_progress::Active()) return;
    UE_LOGI("multiplayer_menu: Join a game clicked -> opening server browser");
    ui::server_browser_surface::Open();
}

// The row's subscriber, and its first read. A line turned back on is put in at the next menu tick, so the throttle is reset.
void OnLineRow() {
    g_lineHidden = coop::config::ResolveFlag(::coop::config_registry::rows::multiplayer_menu_off);
    g_lastInjectMs = 0;
    UE_LOGI("multiplayer_menu: the Join a game line is %s", g_lineHidden ? "hidden (multiplayer_menu_off)" : "shown");
}

// Inject one button into the menu's NEW GAME list at `index` (0 is above NEW GAME). Idempotent per instance; true if it is in
// place and bound afterwards. `unbound` is the drill's red arm: the click is left unbound, a dev probe's switch on the
// production path, as the browser-state drill's red arms are. Game thread only.
bool InjectOne(void* menu, void* buttonStart, int index, MenuButton& b, const char* label,
               ue_wrap::widget_click::Handler onClick, bool unbound) {
    if (b.Placed(menu)) return true;  // already done
    // A button built on an earlier try whose bind failed is still in this menu, collapsed: only the bind is retried.
    void* btn = (menu == b.builtIn) ? b.ref.Get() : nullptr;
    if (!btn) {
        if (void* old = b.ref.Get()) ue_wrap::widget_click::UnbindClicked(old);
        b.ref.Reset();
        if (!E::InjectCanvasButton(buttonStart, coop::text::FromUtf8Lossy(label).c_str(), &btn, index)) return false;
        b.ref.Set(btn);  // fresh from the inject -- the Set contract's shape
        b.builtIn = menu;
    }
    if (unbound) {
        UE_LOGW("multiplayer_menu: the click bind is switched off by multiplayer_click_bind_off");
    } else if (!ue_wrap::widget_click::BindClicked(btn, onClick)) {
        // A button without its click is no control: it stays collapsed, and the next throttled attempt binds again.
        UE_LOGE("multiplayer_menu: the '%s' button's click could not be bound -- the button stays collapsed", label);
        E::SetWidgetVisibility(btn, 1);  // 1=Collapsed
        return false;
    }
    E::SetWidgetVisibility(btn, 0);  // 0=Visible: the button is whole now (undoes a collapse of a failed try)
    b.shown = 0;
    b.boundIn = menu;
    UE_LOGI("multiplayer_menu: '%s' button injected into menu=%p (button=%p)", label, menu, btn);
    return true;
}

// Inject Join a game at the top, above NEW GAME; it heals alone. A hidden line is not built, and that is its place as wanted.
// Game thread only.
bool DoInject(void* menu) {
    if (g_lineHidden) return true;
    void* buttonStart = ReadPtr(menu, g_buttonStartOff);
    if (!buttonStart) return false;  // menu not fully constructed yet
    return InjectOne(menu, buttonStart, 0, g_join, l10n::T("Join a game"), &OnJoinClicked,
                     coop::dev::multiplayer_click_drill::BindOff());
}

// The current version line: the verdict if the check landed, else the plain identity, so the
// label is never empty. `outdated` selects the amber tint. Game thread.
std::string VersionLine(bool* outdated) {
    std::string line = coop::session_manager::LatestVersionLine(outdated);
    if (line.empty()) {
        if (outdated) *outdated = false;
        // The plain identity: the display version composite.
        line = coop::session_manager::DisplayVersion();
    }
    // A game this Multivoid was not made for is the label's attention too, beside an outdated build.
    if (outdated && coop::game_build::Running().kind != coop::game_build::Kind::Target) *outdated = true;
    return line;
}

// Inject the version label once per menu instance as a sibling of the game's own, then keep
// its text and colour in sync with the verdict. Both are edge-applied, so a UFunction runs
// only on a real change. Game thread only.
void UpdateVersionLabel(void* menu) {
    if (g_txtVersionOff < 0) return;  // txt_version field not resolved -> label disabled
    // Once per menu instance, self-healing if the game rebuilt the menu widget.
    if (menu != g_versionMenu || !g_versionText.Alive()) {
        void* txtVersion = ReadPtr(menu, g_txtVersionOff);
        if (!txtVersion || !R::IsLive(txtVersion)) return;  // a fresh read off the live menu: bare IsLive is the contract
        g_versionText.Reset();
        bool outdated = false;
        const std::string initial = VersionLine(&outdated);
        const std::wstring winit = coop::text::FromUtf8Lossy(initial.c_str(), initial.size());
        void* vt = nullptr;
        if (E::InjectTextRowAbove(txtVersion, winit.c_str(),
                                  &vt, /*outColor=*/nullptr)) {
            g_versionText.Set(vt);  // fresh from the inject
            g_versionMenu = menu;
            g_versionLastLine = initial;
            g_versionLastOutdated = outdated;
            // The block inherits the game label's colour from the style clone, so its own is
            // applied (amber if we already know we are behind), and it must be the
            // colour-and-opacity dispatch: the block is already attached to Slate here, and a raw
            // property write would never repaint.
            const ue_wrap::FLinearColor amber{1.f, 0.78f, 0.35f, 1.f};
            E::SetTextBlockColorDispatch(vt, outdated ? amber : kVersionWhite);
            UE_LOGI("multiplayer_menu: native version label injected (text=%p) ABOVE txt_version=%p",
                    vt, txtVersion);
        }
        return;  // drive text/colour from next tick on
    }
    // Steady state: push text and colour only when the verdict changed. The raw read is legal
    // here, since the branch above validated the reference in the same tick.
    bool outdated = false;
    const std::string line = VersionLine(&outdated);
    if (line != g_versionLastLine) {
        const std::wstring wline = coop::text::FromUtf8Lossy(line.c_str(), line.size());
        E::SetWidgetText(g_versionText.Raw(), wline.c_str());
        g_versionLastLine = line;
    }
    if (outdated != g_versionLastOutdated) {
        const ue_wrap::FLinearColor amber{1.f, 0.78f, 0.35f, 1.f};
        E::SetTextBlockColorDispatch(g_versionText.Raw(), outdated ? amber : kVersionWhite);
        g_versionLastOutdated = outdated;
    }
}

std::string OfflineLine() { return l10n::T("Update check off (Settings > Multiplayer: Connection > Online services)"); }

// The update-check-off line while online services are off; empty, and collapsed, while they are on. The inject API puts a
// block at the top of the label rows, so it sits above the version label, not under it. Game thread only.
void UpdateOfflineLabel(void* menu) {
    if (g_txtVersionOff < 0) return;
    // Only when no update check would run: a Custom master chosen is still asked for its latest build.
    const bool off = coop::net::master_slots::Reason(coop::net::master_slots::SelectedIndex()) ==
                     coop::net::master_slots::OffReason::OnlineServicesOff;
    if (menu != g_offMenu || !g_offText.Alive()) {
        if (!off) return;   // nothing to say: nothing is injected
        if (menu == g_offFailedMenu) return;   // this instance's inject failed once: not retried every tick
        void* txtVersion = ReadPtr(menu, g_txtVersionOff);
        if (!txtVersion || !R::IsLive(txtVersion)) return;
        g_offText.Reset();
        const std::string line = OfflineLine();
        const std::wstring wline = coop::text::FromUtf8Lossy(line.c_str(), line.size());
        void* block = nullptr;
        if (E::InjectTextRowAbove(txtVersion, wline.c_str(), &block, /*outColor=*/nullptr)) {
            g_offText.Set(block);
            g_offMenu = menu;
            g_offShown = true;
            // The colour that must be a dispatch: the block is already attached to Slate.
            E::SetTextBlockColorDispatch(block, kOffDim);
            UE_LOGI("multiplayer_menu: update-check-off line injected (text=%p) above txt_version=%p", block, txtVersion);
        } else {
            g_offFailedMenu = menu;
            UE_LOGW("multiplayer_menu: update-check-off line could not be injected above txt_version=%p", txtVersion);
        }
        return;
    }
    if (off == g_offShown) return;
    const std::string line = off ? OfflineLine() : std::string();
    const std::wstring wline = coop::text::FromUtf8Lossy(line.c_str(), line.size());
    E::SetWidgetText(g_offText.Raw(), wline.c_str());
    E::SetWidgetVisibility(g_offText.Raw(), off ? 0 : 1);   // collapsed: an empty text block still holds a line's height
    g_offShown = off;
}

// The POST observer on the menu's Tick; self is the menu, with no scan. Game thread.
void OnMenuTickPost(void* self, void* /*function*/, void* /*params*/) {
    if (!self) return;
    // Main menu only: the pause menu shares the class but has no NEW GAME button to sit above.
    // While the pause menu is up, the freshness-stamped signal the render-thread HUD reads is
    // published, so the passive overlay is not drawn on top of the modal menu, and nothing below
    // applies.
    if (ue_wrap::ui_menu::IsPauseInstance(self)) {
        ui::pause_menu_state::NotePauseMenuTick();
        pauseFrame.Call(self);
        return;
    }
    // No update check runs on entering the title screen: that is not a request to talk to the
    // master, and it would give the master the player's address before any multiplayer decision.
    // The check rides the browser surface's open, which is such a request; the label shows the
    // local identity until a check has landed. Inject and drive the version label, a child of the
    // menu, so it shows and hides with it.
    UpdateVersionLabel(self);
    UpdateOfflineLabel(self);
    // The thanks roll joins the same rows container as its last row, under the game's own lines;
    // the game's label is its anchor.
    ui::thanks_roll::OnMenuTick(self, ReadPtr(self, g_txtVersionOff));

    // The client loading state: while a join is in progress the whole menu widget is hidden, so
    // only the 3D background remains under the join's cover, and restored when
    // the join completes or cancels. The hide is visual and functional: opacity 0 plus
    // hit-test-invisible, so the player cannot trigger options they cannot see, while the widget
    // keeps ticking so this observer can restore it. Edge-applied.
    {
        const bool hideForJoin = coop::join_progress::Active();
        if (self != g_menuFadeMenu || hideForJoin != g_menuFadeHidden) {
            // 3 is HitTestInvisible (self and children unclickable, still rendered); 0 is Visible.
            E::SetWidgetVisibility(self, hideForJoin ? 3 : 0);
            E::SetWidgetRenderOpacity(self, hideForJoin ? 0.0f : 1.0f);
            g_menuFadeMenu = self;
            g_menuFadeHidden = hideForJoin;
            UE_LOGI("multiplayer_menu: menu %s for connect (opacity %.0f, hit-test %s)",
                    hideForJoin ? "HIDDEN" : "restored", hideForJoin ? 0.0f : 1.0f,
                    hideForJoin ? "off" : "on");
        }
    }

    // Drive the native server browser from this observer rather than a second one on the same
    // UFunction: one owner of the menu tick. The switcher index is read once, before any screen:
    // each compares the switcher's active index against their own, and asking the engine per
    // screen is a dispatch and a frame allocation each, per menu frame, for one answer.
    ui::native_screen::BeginMenuTick(ReadPtr(self, g_switcherOff));
    ui::server_browser_native::OnMenuTick(self, ReadPtr(self, g_switcherOff));
    ui::server_browser_surface::OnMenuTick();   // the dev autoopen, which opens through the door
    // The two small input windows (the address and the name typed in their own sub-windows, the
    // game's Language-window shape); the same observer. They build unconditionally and are only
    // shown by the browser's action grid.
    ui::browser_input_screens::OnMenuTick(self, ReadPtr(self, g_switcherOff));
    ui::native_screen::EndMenuTick();

    // Inject once per menu instance, self-healing if the game tore a button out, throttled to
    // one attempt a second so a persistent failure never hammers the spawn. The menu's Start game screen is adopted here
    // too: it is built with the menu, before any hook, so no event of its own announces it (the host bar's install).
    if ((!g_lineHidden && !g_join.Placed(self)) || !ui::host_bar::Placed(self)) {
        const uint64_t now = ::GetTickCount64();
        if (now - g_lastInjectMs >= 1000) {
            g_lastInjectMs = now;
            DoInject(self);
            ui::host_bar::Install(self);
        }
    }
    g_passMenu = self;
    ++g_passes;

    // A menu re-made while the line is hidden gets no button of ours: the old menu's is let go, so nothing answers for it.
    if (g_lineHidden && g_join.builtIn && g_join.builtIn != self) {
        if (void* old = g_join.ref.Get()) ue_wrap::widget_click::UnbindClicked(old);
        g_join.Forget();
    }

    // While the server browser is open, our buttons are made hit-test-invisible, and restored to visible the moment it
    // closes (edge-applied). The reason once written here, that the overlay's input hook swallowed the mouse release
    // while the browser was up and left a clicked button stuck down, no longer holds: the hook has no browser branch.
    // Whether the block is still needed is unmeasured: the browser-state drill's `block` leg proves the block works,
    // and only a click on a button under the open browser, with the block off, decides whether it is still wanted.
    {
        // Dev red arm of the browser-state drill (a probe, exempt from RULE 2): it never blocks, as the native browser
        // went unblocked before the fix.
        const bool block = !coop::dev::browser_state_drill::Disabled(coop::dev::browser_state_drill::Fix::Block) &&
                           ui::server_browser_surface::IsOpen();
        void* btn = (self == g_join.boundIn) ? g_join.ref.Get() : nullptr;   // a collapsed unbound button is left alone
        // The row's hide goes through the same edge, so a line already in the menu collapses, and comes back, at once.
        const uint8_t want = g_lineHidden ? 1 : block ? 3 : 0;   // 1=Collapsed, 3=HitTestInvisible, 0=Visible
        if (btn && want != g_join.shown) {
            E::SetWidgetVisibility(btn, want);
            g_join.shown = want;
        }
    }

    // The dev drill that clicks the Join button by posted messages; off unless its row is set.
    coop::dev::multiplayer_click_drill::Tick(!g_lineHidden && self == g_join.boundIn ? g_join.ref.Get() : nullptr);
    // The dev drill of F1 in the main menu, which runs with the line shown or hidden; off unless its row is set.
    coop::dev::menu_key_drill::Tick(self);

    mainFrame.Call(self);
}

// The menu class is loaded, and again each time it is listed anew (class_ready): reads its members and registers the Tick
// observer on this listing's Tick. The install needs the class alone, not a menu instance. Refused, said once, when the
// class lacks a member or the observer table is full: no menu buttons for this listing.
bool OnMenuReady(void*, void* const* classes) {
    void* const uiMenuCls = classes[0];

    const ue_wrap::facts::Resolved tick = ue_wrap::facts::ResolveOn(ue_wrap::ui_menu::TickRow(), uiMenuCls);
    g_buttonStartOff = R::FindPropertyOffset(uiMenuCls, prof::name::UiMenuButtonStartProp);
    ue_wrap::ui_menu::ResolveIsPause(uiMenuCls);
    const int32_t isPauseOff = ue_wrap::ui_menu::IsPauseOffset();
    // The game's version label is the anchor for ours; non-fatal if absent, the label just does
    // not inject.
    g_txtVersionOff  = R::FindPropertyOffset(uiMenuCls, prof::name::UiMenuTxtVersionProp);
    // The switcher: non-fatal if absent, only the native screens need it.
    g_switcherOff    = R::FindPropertyOffset(uiMenuCls, L"switcher_widgets");
    if (g_switcherOff < 0)
        UE_LOGW("multiplayer_menu: switcher_widgets offset unresolved -- the native browser "
                "cannot be built this session");
    if (g_txtVersionOff < 0)
        UE_LOGW("multiplayer_menu: txt_version offset unresolved -- native version label disabled");
    // The start button is the only field the inject needs (its vertical box and its slot layout
    // and button style are derived from it); the pause flag gates main versus pause. The label
    // font and colour are set deterministically in the canvas inject.
    // A member the loaded class lacks is a fact of this game build, and a full observer table a
    // capacity fault: either is said once for the listing and refuses it.
    if (!tick || g_buttonStartOff < 0 || isPauseOff < 0) {
        UE_LOGE("multiplayer_menu: the loaded ui_menu_C lacks a member (tick=%p button_start=%d isPause=%d) "
                "-- no menu buttons for this listing", tick.Fn(), g_buttonStartOff, isPauseOff);
        return false;
    }
    if (!GT::RegisterPostObserver(tick, &OnMenuTickPost)) {
        UE_LOGE("multiplayer_menu: RegisterPostObserver(Tick) failed -- observer table full? No menu "
                "buttons for this listing");
        return false;
    }
    g_tickFn = tick.Fn();
    UE_LOGI("multiplayer_menu: INSTALLED (tickFn=%p button_start@+0x%X isPause@+0x%X txt_version@+0x%X)",
            tick.Fn(), static_cast<unsigned>(g_buttonStartOff),
            static_cast<unsigned>(isPauseOff), static_cast<unsigned>(g_txtVersionOff));
    return true;
}

// The class left: the observer on its Tick goes with it, and so does everything read from it or built in a menu of it. The
// next listing registers on its own Tick.
void OnMenuGone(void*) {
    if (g_tickFn) GT::UnregisterObservers(g_tickFn, &OnMenuTickPost);
    g_tickFn = nullptr;
    g_buttonStartOff = g_txtVersionOff = g_switcherOff = -1;
    g_join.Forget();
    g_passMenu = nullptr;
    ui::host_bar::Forget();
}

}  // namespace

void Init() {
    // The menuline drill's red (a probe, exempt from RULE 2): the old return at boot while the row hides the line.
    if (coop::dev::mod_settings_drill::OldBootReturn() &&
        coop::config::ResolveFlag(::coop::config_registry::rows::multiplayer_menu_off)) {
        UE_LOGW("multiplayer_menu: the boot return is on (mod_settings_drill_red=menuline) -- nothing installed");
        return;
    }
    // The thanks list the menu rolls: the embedded copy or the cached one, read once here.
    coop::thanks_list::Init();
    ui::host_session_settings::Init();
    // The menu class may not be loaded the instant Init runs at boot, and how long the game takes to show its menu is not
    // ours to bound: class_ready installs when it is loaded (at once when it already is), on the game thread, and again for
    // each listing of the class after it.
    GT::Post([] {
        // Subscribed before the first read, as the config asks; a later set arrives on the game thread.
        coop::config::Subscribe(::coop::config_registry::rows::multiplayer_menu_off, &OnLineRow);
        OnLineRow();
        static const wchar_t* const kNames[] = {prof::name::UiMenuClass};
        g_group = ue_wrap::class_ready::Watch(kNames, 1, &OnMenuReady, &OnMenuGone, nullptr);
        if (!g_group)
            UE_LOGE("multiplayer_menu: class_ready refused the ui_menu_C watch -- no menu buttons this process");
    });
}

void ForceInjectNow() {
    // The test hook for the menu-proceed scenario: inject deterministically on the live menu,
    // bypassing the observer-timing race in the brief post-bypass screenshot window. Ignores the
    // pause flag, since the caller has already reached the main menu. Game thread only.
    if (!ue_wrap::class_ready::IsReady(g_group)) { UE_LOGW("multiplayer_menu: ForceInjectNow -- the ui_menu_C group is not ready"); return; }
    void* menu = ue_wrap::ui_menu::GamemodeMenu();  // in the menu level the gamemode's field holds the main menu
    if (!menu) { UE_LOGW("multiplayer_menu: ForceInjectNow -- no live ui_menu_C"); return; }
    UE_LOGW("multiplayer_menu: ForceInjectNow on menu=%p -> %s", menu,
            g_lineHidden ? "line hidden" : DoInject(menu) ? "injected" : "FAILED");
    ui::host_bar::Install(menu);
    g_passMenu = menu;
}

bool IsInjectedInto(void* menu) {
    if (!menu) return false;
    return g_lineHidden ? menu == g_passMenu : g_join.Placed(menu);
}

bool IsLineHidden() { return g_lineHidden; }

uint32_t MenuPasses() { return g_passes; }

std::optional<uint8_t> VersionLabelVisibility() {
    void* label = g_versionText.Get();
    return label ? ue_wrap::umg::WidgetVisibility(label) : std::nullopt;
}

bool IsButtonInputBlocked() { return g_join.shown == 3; }

std::optional<uint8_t> ButtonVisibility() {
    void* btn = g_join.ref.Get();
    return btn ? ue_wrap::umg::WidgetVisibility(btn) : std::nullopt;
}

}  // namespace coop::multiplayer_menu
