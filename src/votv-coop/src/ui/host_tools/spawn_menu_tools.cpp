// ui/host_tools/spawn_menu_tools.cpp -- see ui/host_tools/spawn_menu_tools.h.

#include "ui/host_tools/spawn_menu_tools.h"

#include "coop/cheats/sandbox_gate.h"
#include "coop/cheats/world_cheats.h"
#include "coop/player/players_registry.h"
#include "coop/session/local_grants.h"
#include "coop/session/session_ended.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/input_settings.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ui/host_tools/spawn_menu_guest.h"
#include "ui/host_tools/spawn_menu_strip.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_surface.h"
#include "ui/pause_menu_state.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace ui::host_tools::spawn_menu_tools {
namespace {

namespace G  = coop::permissions::grants;
namespace GT = ue_wrap::game_thread;
namespace LG = coop::session::local_grants;
namespace SM = ue_wrap::spawn_menu;
namespace sg = ue_wrap::script_gate;

// The key's own events (mainPlayer.cpp, InpActEvt_spawnmenu_..._2 the press and _3 the release).
UE_FACT_FN(kRowKeyPress, "spawn_menu_tools", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_2", Declared);
UE_FACT_FN(kRowKeyRelease, "spawn_menu_tools", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_3", Declared);
constexpr int kTagPress = 0x534D5450;    // 'SMTP'
constexpr int kTagRelease = 0x534D5452;  // 'SMTR'

constexpr const char* kHold = "the spawn menu switch";
constexpr uint64_t kReadEveryMs = 500;

std::atomic<bool> g_on{false};           // the watches are armed
std::atomic<bool> g_modeOffers{false};   // the last read: the mode was read and gives no menu of its own
std::atomic<uint64_t> g_readAt{0};
std::mutex g_keyMutex;
std::string g_key;                       // guarded by g_keyMutex

void* Local() { return coop::players::Registry::Get().Local(); }
bool Right() { return coop::cheats::world_cheats::On() && LG::Has(G::Projected::SandboxMenu); }

// The game gives no menu of its own only where its cheat gate was read and is shut.
bool ModeOffers() {
    bool allowed = false;
    return ue_wrap::game_mode::CheatsAllowed(allowed) && !allowed;
}

// Another surface owns the input: the pause menu, an interface of the game, a modal of ours or a join's cover.
bool OwnedElsewhere(void* local) {
    return ui::pause_menu_state::IsPauseMenuOpen() || SM::InterfaceUp(local) || ui::native_surface::ModalShown() ||
           ui::native_surface::CoverStands();
}

// The menu goes, in the form that suits who owns the input now.
void DropMenu(const char* why) {
    void* const local = Local();
    if (OwnedElsewhere(local)) SM::Collapse();
    else SM::Close(local);
    UE_LOGI("spawn_menu_tools: the menu is closed (%s)", why);
}

// Posted by a press. Over our own menu it opens again, as the game's press does: its opened() forgets a click into the
// search box, so the next release closes. A menu the game opened itself is left to the game.
void OpenOnPress() {
    void* const local = Local();
    const bool gameOpenedIt = SM::Visible() && !SM::IsOpen();
    if (g_on.load(std::memory_order_acquire) && local && !gameOpenedIt && Right() && !OwnedElsewhere(local) &&
        SM::Open(local)) {
        spawn_menu_guest::OnOpened();
        spawn_menu_strip::OnMenuShown();
    }
}

// Posted by a release, behind the press's open. The game's own release block's two guards, the interface and the box,
// and every other owner of the input: under one the release closes nothing.
void CloseOnRelease() {
    void* const local = Local();
    if (SM::IsOpen() && !OwnedElsewhere(local) && !SM::HeldByBox()) SM::Close(local);
}

void OnPressRan(const sg::Call& c) {
    if (c.object == Local()) GT::Post([] { OpenOnPress(); });
}

void OnReleaseRan(const sg::Call& c) {
    if (c.object == Local()) GT::Post([] { CloseOnRelease(); });
}

// The watches stand and the gate is held only while the switch is on. Game thread.
void Apply(bool on) {
    UE_ASSERT_GAME_THREAD("spawn_menu_tools::Apply");
    if (on == g_on.load(std::memory_order_acquire)) return;
    if (on) {
        sg::Acquire(kHold);
        if (!sg::WatchName(kRowKeyPress, kTagPress, nullptr, &OnPressRan) ||
            !sg::WatchName(kRowKeyRelease, kTagRelease, nullptr, &OnReleaseRan))
            UE_LOGE("spawn_menu_tools: a watch on the spawn menu's key was refused -- the key does not open the menu");
        spawn_menu_guest::Arm(true);
        g_on.store(true, std::memory_order_release);
    } else {
        g_on.store(false, std::memory_order_release);
        sg::UnwatchName(kRowKeyPress, kTagPress, nullptr, &OnPressRan);
        sg::UnwatchName(kRowKeyRelease, kTagRelease, nullptr, &OnReleaseRan);
        if (SM::IsOpen()) DropMenu("the switch is off");
        spawn_menu_guest::Arm(false);
        sg::Release(kHold);
    }
    UE_LOGI("spawn_menu_tools: the spawn menu on its key is %s", on ? "on" : "off");
}

void OnSessionEnd() {
    Apply(false);
    spawn_menu_strip::ResetChoices();
}

// net.cheats went off: the switch is let go and a menu of ours closes.
void OnCheatsChanged(bool on) {
    if (!on) Apply(false);
}

// The pause menu's own tick: it owns the input, so a menu of ours under it only goes.
void OnPauseFrame(void*) {
    if (!SM::IsOpen()) return;
    SM::Collapse();
    UE_LOGI("spawn_menu_tools: the menu is closed (the pause menu is up)");
}

// sandbox_gate: this guest's right is gone. A menu that is up, the game's own or ours, is closed, and the switch goes
// off, so that a later grant opens nothing by itself.
void OnRightGone() {
    if (SM::Visible()) DropMenu("the right is gone");
    Apply(false);
}

void Refresh() {
    g_modeOffers.store(ModeOffers(), std::memory_order_release);
    std::vector<ue_wrap::input_settings::KeyUse> rows;
    if (!ue_wrap::input_settings::ReadMappings(rows)) return;
    std::string key;
    for (const auto& r : rows)
        if (!r.axis && r.action == "spawnmenu") {
            key = r.key;
            break;
        }
    std::lock_guard<std::mutex> lock(g_keyMutex);
    g_key = std::move(key);
}

}  // namespace

void Install() {
    static bool sInstalled = false;
    if (sInstalled) return;
    sInstalled = true;
    coop::session_ended::surfaces.Add(&OnSessionEnd);
    coop::cheats::sandbox_gate::menuRightGone.Add(&OnRightGone);
    coop::cheats::world_cheats::AddChangeListener(&OnCheatsChanged);
    coop::multiplayer_menu::pauseFrame.Add(&OnPauseFrame);
    spawn_menu_strip::Install();
}

bool OfferedNow() { return ModeOffers() && Right(); }

Panel Read() {
    const uint64_t now = ::GetTickCount64();
    uint64_t at = g_readAt.load(std::memory_order_acquire);
    if ((at == 0 || now - at >= kReadEveryMs) && g_readAt.compare_exchange_strong(at, now))
        GT::Post([] { Refresh(); });
    Panel p;
    p.offered = g_modeOffers.load(std::memory_order_acquire) && Right();
    p.on = g_on.load(std::memory_order_acquire);
    std::lock_guard<std::mutex> lock(g_keyMutex);
    std::snprintf(p.key, sizeof(p.key), "%s", g_key.c_str());
    return p;
}

void SetSwitch(bool on) {
    GT::Post([on] {
        if (on && !OfferedNow()) {
            UE_LOGW("spawn_menu_tools: the switch stays off -- it is not offered here to this player");
            return;
        }
        Apply(on);
    });
}

void OnJoinStart() {
    GT::Post([] { Apply(false); });
}

}  // namespace ui::host_tools::spawn_menu_tools
