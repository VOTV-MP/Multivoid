// ui/native_surface.cpp -- see ui/native_surface.h.

#include "ui/native_surface.h"

#include "coop/dev/native_dialog_drill.h"  // the drill's two red-arm seams
#include "coop/input/input_owner.h"     // InterfaceOwnsInput: the game's own interface owns the player's input
#include "ui/pause_menu_state.h"        // IsPauseMenuOpen: the pause menu owns the player's input
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/input_mode.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_focus.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

namespace ui::native_surface {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace IM = ue_wrap::input_mode;
namespace WI = ue_wrap::world_identity;
namespace GT = ue_wrap::game_thread;

struct Entry {
    uint32_t id = 0;
    ue_wrap::GcPin pin;
    void* root = nullptr;
    int32_t idx = -1;
    int z = 0;
    Input input = Input::None;
    Callbacks cb;
    bool onViewport = false;
    bool setMode = false;     // Show put the input mode UI-only, so Hide puts it back
    bool setCursor = false;   // Show turned the cursor on, so Hide turns it off
    uint32_t worldGen = 0;    // world_identity::Generation() when it went on the viewport
};

std::vector<Entry> g_entries;   // game thread only, in the order Show was called
uint32_t g_nextId = 0;
std::atomic<bool> g_initQueued{false};
bool g_inited = false;
std::vector<ReadyFn> g_ready;

// The game's menu, when it held the keyboard focus as the first modal went up (null otherwise): the menu's own key handler
// (ui_menu_C::OnKeyDown) runs only while the focus is on the menu or inside it, and a click in our window moves the focus to the
// viewport. Where the menu answers Escape with a page change (the pause menu, Settings, Help, Credits, Achievements, Stats; the
// main menu's save page answers nothing) it would hear it no more. Hide of the last modal gives the focus back.
ue_wrap::CachedObjRef g_menuFocus;

// A menu is on the screen in the menu world and while the pause menu is up. Unknown (a travel in flight) is the menu's.
bool MenuOnScreen() {
    return WI::CurrentWorldKind() != WI::WorldKind::Gameplay || ui::pause_menu_state::IsPauseMenuOpen();
}

// A menu owns the player's input while it is on the screen, and the game's own interface (the in-game computer, the notebook)
// does while it is open; only the world in play, with neither, leaves a modal to take the mode itself. Nothing is set that
// cannot be given back.
bool InputOwnedElsewhere() {
    return MenuOnScreen() || coop::input::input_owner::InterfaceOwnsInput();
}

void RememberMenuFocus() {
    namespace UI = ue_wrap::ui_menu;
    g_menuFocus.Reset();
    void* const menu = UI::GamemodeMenu();
    bool holds = false;
    if (!menu) return;
    if (!ue_wrap::umg::HoldsUserFocus(menu, holds)) {
        UE_LOGW("native_surface: the menu %p's keyboard focus could not be read -- it is not given back when the window closes", menu);
        return;
    }
    if (holds) {
        g_menuFocus.Set(menu);
        UE_LOGI("native_surface: the menu %p holds the keyboard as the first modal goes up -- it gets it back at the last Hide", menu);
    }
}

// The last modal is gone: the menu that held the keyboard before it goes back to holding it. After a level travel or the menu
// going, the remembered menu is only forgotten (`give` false): the next world sets its own focus. A menu that left the screen
// meanwhile (the pause menu's widget outlives its closing) is forgotten too.
void ForgetMenuFocus(bool give) {
    void* const menu = g_menuFocus.Get();
    g_menuFocus.Reset();
    if (give && menu && !MenuOnScreen()) {
        UE_LOGI("native_surface: the last modal left, but the menu %p is no longer on the screen -- the keyboard is not given back", menu);
        return;
    }
    if (give && menu && coop::dev::native_dialog_drill::TakeGiveBackSkip()) {
        UE_LOGI("native_surface: the last modal left -- the drill's control skipped giving the keyboard back to the menu %p", menu);
        return;
    }
    if (give && menu) {
        const bool called = ue_wrap::umg::SetUserFocus(menu);
        UE_LOGI("native_surface: the last modal left -- the keyboard goes back to the menu %p (call %s)", menu, called ? "made" : "refused");
    }
}

// The surface whose key a press answers: the one that took the keys when the press was seen. A press posted behind another
// one, or behind a click, finds its surface gone and is dropped, so it never answers the dialog that comes up next.
void Deliver(Key key, uint32_t surfaceId) {
    KeyHandler fn = nullptr;
    for (const Entry& e : g_entries)
        if (e.id == surfaceId && e.onViewport && e.input == Input::Modal && e.cb.onKey) fn = e.cb.onKey;
    if (fn) fn(key);
}

// Id of the surface that takes the keys now, 0 for none. Written on the game thread, read on the window procedure's thread.
std::atomic<uint32_t> g_keySurface{0};

// On the window procedure's thread: hand the key and the surface that took it to the game thread, which owns the surfaces.
void OnKeySink(Key key) {
    const uint32_t surfaceId = g_keySurface.load(std::memory_order_relaxed);
    GT::Post([key, surfaceId] { Deliver(key, surfaceId); });
}

void UpdateSink() {
    uint32_t keyed = 0;
    bool navKeys = false;
    for (const Entry& e : g_entries) {
        if (!e.onViewport || e.input != Input::Modal || !e.cb.onKey) continue;
        keyed = e.id;
        navKeys = e.cb.navKeys;
    }
    // The native_dialog_drill's red arm: no key sink, so Escape and Enter reach nobody.
    if (coop::dev::native_dialog_drill::Disabled(coop::dev::native_dialog_drill::Fix::Keys)) keyed = 0;
    g_keySurface.store(keyed, std::memory_order_relaxed);
    ui::native_keys::SetModalKeySink(keyed != 0 ? &OnKeySink : nullptr, keyed != 0 && navKeys);
}

bool ShowNow(Entry& e) {
    E::SetWidgetVisibility(e.root, e.cb.rootVisibility);   // Visible by default: the scrim of a dialog takes the clicks
    if (!E::AddWidgetToViewport(e.root, e.z)) {
        UE_LOGE("native_surface: AddToViewport refused surface %u (root %p) -- it cannot show", e.id, e.root);
        return false;
    }
    e.onViewport = true;
    e.worldGen = WI::Generation();
    if (e.input == Input::Modal && !g_menuFocus.Get()) RememberMenuFocus();   // before the input mode below moves the focus
    if (e.input == Input::Modal && !InputOwnedElsewhere()) {
        void* const pc = IM::LocalPlayerController();
        bool wasShown = true;
        const bool read = pc && IM::CursorShown(pc, wasShown);
        e.setMode = pc && IM::SetUiOnly(pc, e.root);
        e.setCursor = read && !wasShown && IM::SetCursorShown(pc, true);
        if (!e.setMode || (read && !wasShown && !e.setCursor))
            UE_LOGE("native_surface: surface %u is up over the world but the input hand-over failed (controller=%p "
                    "uiOnly=%d cursor read=%d set=%d) -- the player may be unable to answer it", e.id, pc,
                    e.setMode ? 1 : 0, read ? 1 : 0, e.setCursor ? 1 : 0);
    }
    return true;
}

// Off the viewport if it is still live (the engine drops a dead world's viewport widgets itself); the input given back only
// when asked: after a level travel the controller is the next world's, which sets its own mode.
void TakeOff(Entry& e, bool restoreInput) {
    if (e.onViewport && R::IsLiveByIndex(e.root, e.idx)) E::RemoveWidgetFromViewport(e.root);
    e.onViewport = false;
    if (restoreInput && (e.setMode || e.setCursor)) {
        if (void* const pc = IM::LocalPlayerController()) {
            if (e.setCursor) IM::SetCursorShown(pc, false);
            if (e.setMode) IM::SetGameOnly(pc);
        }
    }
    e.setMode = e.setCursor = false;
}

// The shown Modal that gives way to a waiting one, as its index; g_entries.size() when there is none.
size_t YieldingShown() {
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        if (e.onViewport && e.input == Input::Modal && e.cb.yields) return i;
    }
    return g_entries.size();
}

// Takes a surface off for a waiting one: the input given back, the entry and its pin gone, then its owner told, who may
// Show or Hide from there.
void GiveWay(size_t i) {
    const ReleasedFn told = g_entries[i].cb.onReleased;
    UE_LOGI("native_surface: surface %u released (it gave way) -- hidden and unpinned", g_entries[i].id);
    TakeOff(g_entries[i], /*restoreInput*/ !InputOwnedElsewhere());
    g_entries.erase(g_entries.begin() + static_cast<std::ptrdiff_t>(i));
    if (told) told();
}

// Shows what waits and can show. A surface that cannot be put on the viewport leaves the list; its owner is told through
// onReleased, except the one `caller` is showing right now, whose owner learns of it from the invalid handle Show returns.
void Pump(uint32_t caller = 0) {
    std::vector<ReleasedFn> told;
    for (size_t i = 0; i < g_entries.size();) {
        Entry& e = g_entries[i];
        if (e.onViewport) { ++i; continue; }
        const bool behind = e.input == Input::Modal && ModalShown();
        const size_t yielding = behind ? YieldingShown() : g_entries.size();
        if (behind && yielding == g_entries.size()) { ++i; continue; }
        if (!ViewportReady()) break;
        if (behind) {
            GiveWay(yielding);
            i = 0;   // the entries moved, and the owner told may have changed them: the walk starts again
            continue;
        }
        if (!ShowNow(e)) {
            if (e.id != caller && e.cb.onReleased) told.push_back(e.cb.onReleased);
            g_entries.erase(g_entries.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
    UpdateSink();
    for (ReleasedFn fn : told) fn();
}

void NotifyReady() {
    Pump();
    const std::vector<ReadyFn> copy = g_ready;
    for (ReadyFn fn : copy) fn();
}

// Drops the shown surfaces (all of them, or the ones shown in an earlier world), then tells their owners.
void ReleaseShown(bool all) {
    // The native_dialog_drill's red arm: a level travel leaves its surfaces on the viewport and pinned.
    if (!all && coop::dev::native_dialog_drill::Disabled(coop::dev::native_dialog_drill::Fix::Release)) return;
    std::vector<ReleasedFn> told;
    const uint32_t gen = WI::Generation();
    for (size_t i = 0; i < g_entries.size();) {
        Entry& e = g_entries[i];
        if (!e.onViewport || (!all && e.worldGen == gen)) { ++i; continue; }
        TakeOff(e, /*restoreInput*/ false);
        UE_LOGI("native_surface: surface %u released (%s) -- hidden and unpinned", e.id, all ? "the menu went" : "level travel");
        if (e.cb.onReleased) told.push_back(e.cb.onReleased);
        g_entries.erase(g_entries.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!ModalShown()) ForgetMenuFocus(/*give*/ false);
    UpdateSink();
    for (ReleasedFn fn : told) fn();
    NotifyReady();
}

void OnWorldEdge() noexcept {
    GT::Post([] { ReleaseShown(false); });
}

bool OnMenuReady(void*, void* const*) {
    GT::Post([] {
        // The menu is up: the assets load and a world context exists, so the brush selftest can run (once).
        static bool s_selftest = false;
        if (!s_selftest) { s_selftest = true; ue_wrap::slate_brush::RunSelftest(); }
        NotifyReady();
    });
    return true;
}

void OnMenuGone(void*) {
    GT::Post([] { ReleaseShown(true); });
}

void InitOnGameThread() {
    if (g_inited) return;
    g_inited = true;
    WI::AddWorldChangeListener(&OnWorldEdge);
    static const wchar_t* const kNames[] = {ue_wrap::profile::name::UiMenuClass};
    if (!ue_wrap::class_ready::Watch(kNames, 1, &OnMenuReady, &OnMenuGone, nullptr))
        UE_LOGE("native_surface: class_ready refused the ui_menu_C watch -- a surface is not released when the menu goes");
}

}  // namespace

bool ViewportReady() {
    if (!WI::CurrentWorld()) return false;
    ue_wrap::FVector2D v;
    return E::GetViewportSize(v) && v.X > 0.f && v.Y > 0.f;
}

void Init() {
    if (g_initQueued.exchange(true)) return;
    GT::Post([] { InitOnGameThread(); });
}

void AddReadyListener(ReadyFn fn) {
    UE_ASSERT_GAME_THREAD("native_surface::AddReadyListener");
    if (!fn) return;
    for (ReadyFn f : g_ready)
        if (f == fn) return;
    g_ready.push_back(fn);
}

Handle Show(void* rootWidget, int zOrder, Input input, Callbacks callbacks) {
    UE_ASSERT_GAME_THREAD("native_surface::Show");
    InitOnGameThread();
    if (!rootWidget) return {};
    Entry e;
    if (!e.pin.Pin(rootWidget)) {
        UE_LOGE("native_surface: root %p could not be pinned -- the surface is not shown", rootWidget);
        return {};
    }
    e.id = ++g_nextId;
    e.root = rootWidget;
    e.idx = R::InternalIndexOf(rootWidget);
    e.z = zOrder;
    e.input = input;
    e.cb = callbacks;
    const uint32_t id = e.id;
    g_entries.push_back(std::move(e));
    Pump(id);
    for (const Entry& held : g_entries)
        if (held.id == id) return Handle{id};
    return {};   // it could not be put on the viewport: nothing is held
}

void Hide(Handle handle) {
    UE_ASSERT_GAME_THREAD("native_surface::Hide");
    if (!handle.valid()) return;
    for (size_t i = 0; i < g_entries.size(); ++i) {
        if (g_entries[i].id != handle.id) continue;
        TakeOff(g_entries[i], /*restoreInput*/ !InputOwnedElsewhere());
        g_entries.erase(g_entries.begin() + static_cast<std::ptrdiff_t>(i));   // the pin goes with the entry
        Pump();   // the next waiting modal takes its turn
        if (!ModalShown()) ForgetMenuFocus(/*give*/ true);
        return;
    }
}

bool IsShown(Handle handle) {
    for (const Entry& e : g_entries)
        if (e.id == handle.id) return e.onViewport;
    return false;
}

int HeldCount() { return static_cast<int>(g_entries.size()); }

int ModalCount() {
    int n = 0;
    for (const Entry& e : g_entries)
        if (e.input == Input::Modal) ++n;
    return n;
}

bool ModalShown() {
    for (const Entry& e : g_entries)
        if (e.onViewport && e.input == Input::Modal) return true;
    return false;
}

}  // namespace ui::native_surface
