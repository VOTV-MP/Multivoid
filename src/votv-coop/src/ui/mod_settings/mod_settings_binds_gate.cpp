// ui/mod_settings/mod_settings_binds_gate.cpp -- the script-gate hold and watches of the Binds screen's voice rows. The game's own
// setBind, gen and saveKeybinds are called by name inside Blueprint graphs, which no process-event hook sees, so the rows need the
// gate; and a hold taxes every Blueprint call of the game, so it is taken when the Binds button is pressed and given back on every
// way out of the screen. See mod_settings_binds_detail.h.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_binds_detail.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

namespace ui::mod_settings {
namespace detail::binds {
namespace {

namespace sg = ue_wrap::script_gate;
namespace NS = ui::native_screen;

UE_FACT_FN(kRowGen, "mod_settings", L"ui_keybinds_C", L"gen", Declared);

constexpr int kTagGen = 0x4D534233;   // 'MSB3'

constexpr const char* kHold = "the Binds screen";

bool           g_held = false;
bool           g_listening = false;
const char*    g_failure = nullptr;
BindsCounts    g_seen;

void Take(const char* why) {
    if (g_held) return;
    g_held = true;
    ++g_seen.holds;
    sg::Acquire(kHold);
    UE_LOGI("%s: binds: script-gate hold TAKEN (%s)", kTag, why);
}

void Release(const char* why) {
    if (!g_held) return;
    g_held = false;
    ++g_seen.releases;
    sg::Release(kHold);
    UE_LOGI("%s: binds: script-gate hold RELEASED (%s)", kTag, why);
}

// A world that goes takes its screens with it, whatever way the player left them.
void OnWorldChange() noexcept { Release("the world changed"); }

// The game's gen() has rebuilt its list of rows (the screen opened, or its own Reset was pressed): ours are found in it again.
void OnGenPost(const sg::Call& c) {
    if (!g_held || !c.object) return;
    ++g_seen.gens;
    OnListRebuilt(c.object);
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
    {kRowGen, kTagGen, nullptr, &OnGenPost, "ui_keybinds_C.gen"},
};

}  // namespace

GateState DriveGate(const char** deadWhich) {
    if (!g_listening) g_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    bool pending = !g_listening;
    for (G& g : g_g) {
        if (!g.registered) g.registered = sg::WatchName(g.row, g.tag, g.pre, g.post);
        if (!g.registered) pending = true;
    }
    sg::ResolvePendingNames();
    for (const G& g : g_g) {
        if (!g.registered) continue;
        if (!sg::NameWatchSettled(g.row, g.tag)) {
            pending = true;
        } else if (!sg::NameWatchLive(g.row, g.tag)) {
            *deadWhich = g.label;
            return GateState::Dead;
        }
    }
    return pending ? GateState::Pending : GateState::Live;
}

void OnBindsOpened() {
    ++g_seen.opened;
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const keybinds = menu ? NS::DonorField(menu, L"umg_keybinds") : nullptr;
    if (!keybinds) {
        UE_LOGW("%s: binds: the menu %p that opened Binds holds no umg_keybinds: no voice rows", kTag, menu);
        return;
    }
    Take("the Binds button was pressed");
    const char* why = "";
    if (!EnsureRows(keybinds, &why)) {
        g_failure = why;
        UE_LOGE("%s: binds: the voice rows were not built: %s", kTag, why);
        return;
    }
    g_failure = nullptr;
}

void OnBindsExit() {
    ++g_seen.exits;
    Release("the Binds screen's Back was pressed");
}

void OnSettingsMoved(const char* why) { Release(why); }

}  // namespace detail::binds

BindsCounts BindsSeen() { return detail::binds::g_seen; }
bool BindsHeld() { return detail::binds::g_held; }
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

}  // namespace ui::mod_settings
