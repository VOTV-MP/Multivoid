// ui/mod_settings/mod_settings_binds_gate.cpp -- the script-gate hold and watches of the Binds screen's voice rows. The game's own
// setBind, gen and saveKeybinds are called by name inside Blueprint graphs, which no process-event hook sees, so the rows need the
// gate; and a hold taxes every Blueprint call of the game, so it is taken when the Binds button is pressed and given back on every
// way out of the screen. See mod_settings_binds_detail.h.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_binds_detail.h"

#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace ui::mod_settings {
namespace detail::binds {
namespace {

namespace sg = ue_wrap::script_gate;
namespace NS = ui::native_screen;

UE_FACT_FN(kRowSetBind, "mod_settings", L"ui_keybinds_C", L"setBind", Declared);
UE_FACT_FN(kRowSlotSetBind, "mod_settings", L"uicomp_keybindSlot_C", L"setBind", Declared);
UE_FACT_FN(kRowGen, "mod_settings", L"ui_keybinds_C", L"gen", Declared);

constexpr int kTagSetBind     = 0x4D534231;   // 'MSB1'
constexpr int kTagSlotSetBind = 0x4D534232;   // 'MSB2'
constexpr int kTagGen         = 0x4D534233;   // 'MSB3'

constexpr const char* kHold = "the Binds screen";

bool           g_held = false;
bool           g_listening = false;
bool           g_noCancel = false;   // dev red arm: the game's setBind runs on our rows
const char*    g_failure = nullptr;
BindsCounts    g_seen;

void Take(const char* why) {
    if (g_held) return;
    g_held = true;
    ++g_seen.holds;
    sg::Acquire(kHold);
    UE_LOGI("%s: binds: script-gate hold TAKEN (%s); the gen watch: settled=%d live=%d", kTag, why,
            sg::NameWatchSettled(kRowGen, kTagGen) ? 1 : 0, sg::NameWatchLive(kRowGen, kTagGen) ? 1 : 0);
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
// goes to the voice row instead; then the steps the body takes after its writes are taken here.
sg::Verdict OnSetBindPre(const sg::Call& c) {
    static ue_wrap::reflection::ParamOffset keyParam{L"key"}, senderParam{L"sender"};
    const int32_t senderAt = c.locals ? senderParam.Of(c.function) : -1;
    void* const sender = senderAt < 0 ? nullptr : *reinterpret_cast<void**>(c.locals + senderAt);
    const int row = RowOfSlot(sender);
    if (row < 0) return sg::Verdict::Run;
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
    if (row < 0) return sg::Verdict::Run;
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

void OnGameReset() {
    ++g_seen.gameResets;
    UE_LOGI("%s: binds: the game's Reset handler fired (held=%d, gens so far %u)", kTag, g_held ? 1 : 0, g_seen.gens);
}

void OnSettingsMoved(const char* why) { Release(why); }

}  // namespace detail::binds

void DevBindsNoCancel(bool on) { detail::binds::g_noCancel = on; }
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

}  // namespace ui::mod_settings
