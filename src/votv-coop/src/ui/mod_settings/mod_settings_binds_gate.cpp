// ui/mod_settings/mod_settings_binds_gate.cpp -- the script-gate hold and watches of the Binds screen's key rows. The game's own
// setBind, gen and saveKeybinds are called by name inside Blueprint graphs, which no process-event hook sees, so the rows need the
// gate; and a hold taxes every Blueprint call of the game, so it is taken when the Binds button is pressed and given back on every
// way out of the screen. See mod_settings_binds_detail.h.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_binds_detail.h"

#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace ui::mod_settings {
namespace detail::binds {
namespace {

namespace sg = ue_wrap::script_gate;
namespace NS = ui::native_screen;

UE_FACT_FN(kRowSetBind, "mod_settings", L"ui_keybinds_C", L"setBind", Declared);
UE_FACT_FN(kRowSlotSetBind, "mod_settings", L"uicomp_keybindSlot_C", L"setBind", Declared);
UE_FACT_FN(kRowGen, "mod_settings", L"ui_keybinds_C", L"gen", Declared);
UE_FACT_FN(kRowResume, "mod_settings", L"ui_settings_C", L"resume", Declared);
UE_FACT_FN(kRowMenuResume, "mod_settings", L"ui_menu_C", L"resume", Declared);

constexpr int kTagSetBind     = 0x4D534231;   // 'MSB1'
constexpr int kTagSlotSetBind = 0x4D534232;   // 'MSB2'
constexpr int kTagGen         = 0x4D534233;   // 'MSB3'
constexpr int kTagResume      = 0x4D534234;   // 'MSB4'
constexpr int kTagMenuResume  = 0x4D534235;   // 'MSB5'

constexpr const char* kHold = "the Binds screen";

constexpr uint8_t kCollapsed = 1, kHidden = 2;   // ESlateVisibility

bool           g_held = false;
bool           g_listening = false;
bool           g_noCancel = false;       // dev red arm: the game's setBind runs on our rows
bool           g_noEscapeRelease = false;  // dev red arm: leaving the screen without its Back gives the hold back by no route
bool           g_pageReadable = false;   // at the take, the Binds screen was seen as the switcher's active page
bool           g_refusedSaid = false;    // the refusal to list rows without live watches was logged
bool           g_unreadSaid = false;     // this hold's unreadable page was logged
const char*    g_failure = nullptr;
BindsCounts    g_seen;

void Take(const char* why, bool shown) {
    if (g_held) return;
    g_held = true;
    g_unreadSaid = false;
    ++g_seen.holds;
    sg::Acquire(kHold);
    UE_LOGI("%s: binds: script-gate hold TAKEN (%s); the Binds screen is the shown page: %s", kTag, why, shown ? "yes" : "NOT read");
}

void Release(const char* why) {
    if (!g_held) return;
    g_held = false;
    ++g_seen.releases;
    sg::Release(kHold);
    UE_LOGI("%s: binds: script-gate hold RELEASED (%s)", kTag, why);
}

// The page the menu's switcher holds active, null when it cannot be asked.
void* ActivePage() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const switcher = menu ? NS::DonorField(menu, kMenuSwitcher) : nullptr;
    void* const cls = ue_wrap::reflection::FindClass(L"WidgetSwitcher");
    void* const fn = cls ? ue_wrap::reflection::FindFunction(cls, L"GetActiveWidget") : nullptr;
    if (!switcher || !fn) return nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(switcher, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

// Whether the Binds screen is the page the switcher holds. Unread when the page cannot be asked, which says nothing of the screen.
enum class View { Shown, Gone, Unread };

View ViewOfScreen() {
    void* const screen = ScreenWidget();
    if (!screen) return View::Gone;
    void* const page = ActivePage();
    if (!page) return View::Unread;
    return page == screen ? View::Shown : View::Gone;
}

bool ScreenIsShown() { return ViewOfScreen() == View::Shown; }

// Every way out of the screen but its Back (Escape, the pause menu closing) reaches no handler of ours but the settings screen's
// and the menu's resume, which are watched; and when the page is READ and is no longer the screen at any event the watches do see,
// the hold is given back here too. Only when the page was read as shown at the take, and never on a page that cannot be read: an
// unreadable switcher never takes the rows' own watches away.
View CheckView(const char* where) {
    if (!g_held || !g_pageReadable || g_noEscapeRelease) return View::Shown;
    const View v = ViewOfScreen();
    if (v != View::Gone) return v;
    char why[96];
    std::snprintf(why, sizeof(why), "the Binds screen is no longer the shown page, seen at %s", where);
    Release(why);
    return v;
}

// A call on one of our rows with the page unreadable is refused all the same (the game's body must not run on it); said once a hold.
void NoteUnread(View v) {
    if (v != View::Unread || g_unreadSaid) return;
    g_unreadSaid = true;
    UE_LOGW("%s: binds: the menu's page could not be read at a call on a key row: the call is refused and the hold stays", kTag);
}

// A world that goes takes its screens with it, whatever way the player left them.
void OnWorldChange() noexcept { Release("the world changed"); }

// The key a body's FKey parameter names, as the engine spells it; empty when the frame has no such parameter.
std::string KeyParam(const sg::Call& c, ue_wrap::reflection::ParamOffset& param) {
    const int32_t off = c.locals ? param.Of(c.function) : -1;
    if (off < 0) return std::string();
    ue_wrap::reflection::FName name{};
    std::memcpy(&name, c.locals + off, sizeof(name));
    return calls::Narrow(ue_wrap::reflection::ToString(name));
}

// ui_keybinds::setBind(key, sender), the one write the game makes for a capture: when the row is one of ours, its body would grow
// the game's key arrays at our row's index and have saveKeybinds add an input mapping for it, so the body is refused and the key
// goes to the key row instead; then the steps the body takes after its writes are taken here.
sg::Verdict OnSetBindPre(const sg::Call& c) {
    static ue_wrap::reflection::ParamOffset keyParam{L"key"}, senderParam{L"sender"};
    const int32_t senderAt = c.locals ? senderParam.Of(c.function) : -1;
    void* const sender = senderAt < 0 ? nullptr : *reinterpret_cast<void**>(c.locals + senderAt);
    const int row = RowOfSlot(sender);
    if (row < 0) return sg::Verdict::Run;   // a game's row: the page is not asked
    NoteUnread(CheckView("the game's setBind"));
    ++g_seen.captures;
    const std::string key = KeyParam(c, keyParam);
    if (g_noCancel) {
        UE_LOGW("%s: binds: the game's setBind(%s) on %s is NOT refused (dev red arm)", kTag, key.c_str(), RowKeyOf(static_cast<size_t>(row)));
        return sg::Verdict::Run;
    }
    UE_LOGI("%s: binds: the game's setBind(%s) on %s refused; the mod takes the key", kTag, key.c_str(), RowKeyOf(static_cast<size_t>(row)));
    ApplyKey(static_cast<size_t>(row), key, true);
    EndCapture(sender);
    return sg::Verdict::Cancel;
}

// uicomp_keybindSlot::setBind(key), the row's own write: its reset button calls it with the row's default key, and its own mouse
// handler with a button a player pressed on it. The same body writes the game's save arrays at the row's index, so it is refused for
// our rows as the screen's is.
sg::Verdict OnSlotSetBindPre(const sg::Call& c) {
    static ue_wrap::reflection::ParamOffset keyParam{L"key"};
    const int row = RowOfSlot(c.object);
    if (row < 0) return sg::Verdict::Run;   // a game's row: the page is not asked
    NoteUnread(CheckView("a row's setBind"));
    const size_t i = static_cast<size_t>(row);
    const std::string key = KeyParam(c, keyParam);
    if (g_noCancel) {
        ++(key == DefaultKeyNameOf(i) ? g_seen.resets : g_seen.captures);
        UE_LOGW("%s: binds: the game's setBind(%s) on %s is NOT refused (dev red arm)", kTag, key.c_str(), RowKeyOf(i));
        return sg::Verdict::Run;
    }
    if (key == DefaultKeyNameOf(i)) {
        ++g_seen.resets;
        UE_LOGI("%s: binds: the game's setBind(%s) on %s refused; the mod resets the row", kTag, key.c_str(), RowKeyOf(i));
        ResetKey(i);
    } else {
        ++g_seen.captures;
        UE_LOGI("%s: binds: the game's setBind(%s) on %s refused; the mod takes the key", kTag, key.c_str(), RowKeyOf(i));
        ApplyKey(i, key, true);
    }
    return sg::Verdict::Cancel;
}

// The game's gen() has rebuilt its list of rows (the screen opened, or its own Reset was pressed): ours are found in it again.
void OnGenPost(const sg::Call& c) {
    if (!g_held || !c.object) return;
    ++g_seen.gens;
    OnListRebuilt(c.object);
    CheckView("the game's gen()");
}

// The settings screen's resume: the game's Escape (ui_menu::OnKeyDown) calls it by name to leave a screen of the menu, and from the
// Binds page it ends in the menu root. No Back handler runs on that route, so this is where the hold is given back. The native
// SetActiveWidgetIndex is not hooked: the resume watch and the page check above cover the route.
void OnResumePost(const sg::Call&) {
    if (!g_held) return;
    ++g_seen.resumes;
    if (g_noEscapeRelease) return;
    Release("the settings screen's resume, the game's Escape");
}

// Whether the menu's own visibility reads as gone from the screen (Collapsed or Hidden).
bool MenuHidden(void* menu) {
    const std::optional<uint8_t> v = ue_wrap::umg::WidgetVisibility(menu);
    return v && (*v == kCollapsed || *v == kHidden);
}

// The menu's own resume (ui_menu_C): the player's pause key, and Escape from a menu page with no screen to return to, call it by
// name, and it ends the menu. In the pause menu that is a close with the page switcher left on the Binds page, which the page
// check cannot see; the close itself comes a frame later (a Delay in the Blueprint), so the call is the signal. In the main menu
// it returns at once and the Binds page stays shown, so the hold stays too.
void OnMenuResumePost(const sg::Call& c) {
    if (!g_held) return;
    ++g_seen.resumes;
    if (g_noEscapeRelease) return;
    if (ue_wrap::ui_menu::IsPauseInstance(c.object)) {
        Release("the pause menu's resume, which closes it");
    } else if (MenuHidden(c.object)) {
        Release("the menu's resume left the menu hidden");
    } else {
        CheckView("the menu's resume");
    }
}

// One watch: its row, tag and callbacks, and whether the gate took it.
struct G {
    const ue_wrap::facts::Function& row;
    int                             tag;
    sg::PreFn                       pre;
    sg::PostFn                      post;
    const char*                     label;
    bool                            registered = false;
};

G g_g[] = {
    {kRowSetBind,     kTagSetBind,     &OnSetBindPre,     nullptr,    "ui_keybinds_C.setBind"},
    {kRowSlotSetBind, kTagSlotSetBind, &OnSlotSetBindPre, nullptr,    "uicomp_keybindSlot_C.setBind"},
    {kRowGen,         kTagGen,         nullptr,           &OnGenPost, "ui_keybinds_C.gen"},
    {kRowResume,      kTagResume,      nullptr,           &OnResumePost, "ui_settings_C.resume"},
    {kRowMenuResume,  kTagMenuResume,  nullptr,           &OnMenuResumePost, "ui_menu_C.resume"},
};

// The first watch of the screen that did not settle live, null when all did: with one missing the game's own setBind could run on
// our rows.
const char* WatchMissing() {
    for (const G& g : g_g)
        if (!g.registered || !sg::NameWatchLive(g.row, g.tag)) return g.label;
    return nullptr;
}

}  // namespace

GateState DriveGate(const char** deadWhich) {
    if (!g_listening) g_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    bool pending = !g_listening;
    for (G& g : g_g) {
        if (g.registered) continue;
        // WatchName settles at the call: a refusal is final, except a gate not installed yet, the one a later call mends.
        if (!sg::IsInstalled()) {
            pending = true;
            continue;
        }
        g.registered = sg::WatchName(g.row, g.tag, g.pre, g.post);
        if (!g.registered) {
            *deadWhich = g.label;
            return GateState::Dead;
        }
    }
    for (const G& g : g_g) {
        if (g.registered && !sg::NameWatchLive(g.row, g.tag)) {
            *deadWhich = g.label;
            return GateState::Dead;
        }
    }
    return pending ? GateState::Pending : GateState::Live;
}

void OnBindsOpened(const char* observerMissing) {
    ++g_seen.opened;
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const keybinds = menu ? NS::DonorField(menu, L"umg_keybinds") : nullptr;
    if (!keybinds) {
        UE_LOGW("%s: binds: the menu %p that opened Binds holds no umg_keybinds: no key rows", kTag, menu);
        return;
    }
    // Every watch and every observer that takes or gives the hold back is live, or there is no hold to give back: no rows, no hold.
    const char* missing = WatchMissing();
    if (!missing) missing = observerMissing;
    if (missing) {
        static char failure[160];
        std::snprintf(failure, sizeof(failure), "the Binds screen's %s is not live", missing);
        g_failure = failure;
        if (!g_refusedSaid) {
            g_refusedSaid = true;
            UE_LOGW("%s: binds: %s: no key rows are listed and no hold is taken", kTag, g_failure);
        }
        return;
    }
    // The rows first: a hold with no row of ours to guard is a tax on every Blueprint call for nothing, and a press on a screen whose
    // rows stand reuses them.
    const char* why = "";
    if (!EnsureRows(keybinds, &why)) {
        g_failure = why;
        UE_LOGE("%s: binds: the key rows were not built: %s", kTag, why);
        return;
    }
    g_failure = nullptr;
    g_pageReadable = ActivePage() == keybinds;   // asked at every press, so a second press does not keep the first one's answer
    Take("the Binds button was pressed", g_pageReadable);
}

void OnBindsExit() {
    ++g_seen.exits;
    Release("the Binds screen's Back was pressed");
}

// The game then says its key binds are reset, of the whole page: ours go back to their defaults with the game's.
void OnGameReset() {
    ++g_seen.gameResets;
    UE_LOGI("%s: binds: the game's Reset handler fired (held=%d, gens so far %u)", kTag, g_held ? 1 : 0, g_seen.gens);
    for (size_t i = 0; i < kRowCount; ++i) ResetKeyOfPage(i);
}

void OnSettingsMoved(const char* why) { Release(why); }

}  // namespace detail::binds

void DevBindsNoCancel(bool on) { detail::binds::g_noCancel = on; }
void DevBindsNoEscapeRelease(bool on) { detail::binds::g_noEscapeRelease = on; }
void DevBindsRelease(const char* why) { detail::binds::Release(why); }
bool BindsShown() { return detail::binds::ScreenIsShown(); }
BindsCounts BindsSeen() { return detail::binds::g_seen; }
bool BindsHeld() { return detail::binds::g_held; }
bool BindsGenWatchLive() {
    return ue_wrap::script_gate::NameWatchLive(detail::binds::kRowGen, detail::binds::kTagGen);
}
const char* BindsFailure() { return detail::binds::g_failure; }
bool BindsListed() { return detail::binds::Listed(); }
void* BindsScreen() { return detail::binds::ScreenWidget(); }
void* BindsScroll() { return detail::binds::ScrollWidget(); }

void* BindsButton(const coop::config_registry::Row* row) {
    const int i = detail::binds::IndexOfConfigRow(row);
    return i < 0 ? nullptr : detail::binds::BindButton(static_cast<size_t>(i));
}
void* BindsResetButton(const coop::config_registry::Row* row) {
    const int i = detail::binds::IndexOfConfigRow(row);
    return i < 0 ? nullptr : detail::binds::ResetButton(static_cast<size_t>(i));
}
bool BindsShownKey(const coop::config_registry::Row* row, std::wstring& out) {
    const int i = detail::binds::IndexOfConfigRow(row);
    return i >= 0 && detail::binds::ShownKey(static_cast<size_t>(i), out);
}
bool BindsRowShown(const coop::config_registry::Row* row) {
    const int i = detail::binds::IndexOfConfigRow(row);
    return i >= 0 && detail::binds::RowShown(static_cast<size_t>(i));
}
bool BindsShownName(const coop::config_registry::Row* row, std::wstring& out) {
    const int i = detail::binds::IndexOfConfigRow(row);
    return i >= 0 && detail::binds::ShownName(static_cast<size_t>(i), out);
}

}  // namespace ui::mod_settings
