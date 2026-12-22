// coop/cheats/sandbox_gate.cpp -- see coop/cheats/sandbox_gate.h.

#include "coop/cheats/sandbox_gate.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/net/session_serial.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ue_wrap/actors/toolgun.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::cheats::sandbox_gate {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace LG = coop::session::local_grants;

// The game's own input events (mainPlayer.cpp:11678 opens the spawn menu, :11788 toggles the cheat menu) and the
// toolgun's two uses (prop_toolgun.cpp:367, 435).
UE_FACT_FN(kRowMenuKey, "sandbox_gate", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_2", Declared);
UE_FACT_FN(kRowCheatKey, "sandbox_gate", L"mainPlayer_C", L"InpActEvt_cheatmenu_K2Node_InputActionEvent_12", Declared);
UE_FACT_FN(kRowGunPrimary, "sandbox_gate", L"prop_toolgun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowGunSecondary, "sandbox_gate", L"prop_toolgun_C", L"playerHandUse_RMB", Declared);
constexpr int kTagMenuKey = 0x53424D4B;    // 'SBMK'
constexpr int kTagCheatKey = 0x5342434B;   // 'SBCK'
constexpr int kTagGunPrimary = 0x53424C4D;    // 'SBLM'
constexpr int kTagGunSecondary = 0x5342524D;  // 'SBRM'

constexpr uint64_t kSayEveryMs = 5000;

coop::net::Session* g_session = nullptr;
bool g_armed = false;
uint64_t g_saidMenu = 0, g_saidCheat = 0;   // when each hint was last said
bool g_saidNoTool = false;
uint32_t g_refusals[static_cast<size_t>(Route::Count)] = {};

void Count(Route route) { ++g_refusals[static_cast<size_t>(route)]; }

// The dev red arm (sandbox_gate_break): the one refusal it names is left out, and the rights drill's step for it must
// fail. It acts only in a process the test rig started, which carries the run's epoch: a player's ini line alone
// removes no refusal.
bool Broken(const char* route) {
    static const std::string broken = [] {
        std::string v = coop::config::ResolveEnum(coop::config_registry::rows::sandbox_gate_break);
        if (v != "none" && coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("sandbox_gate: sandbox_gate_break=%s is ignored outside a process the test rig started", v.c_str());
            v = "none";
        }
        return v;
    }();
    return broken == route;
}

bool ClientSession() {
    return g_session && g_session->running() && g_session->role() == coop::net::Role::Client;
}

// A client the host has not given the Sandbox menu, or has not told yet.
bool Refused() { return ClientSession() && !LG::Has(coop::permissions::grants::Projected::SandboxMenu); }

void Say(const char* line, uint64_t& saidAt) {
    const uint64_t now = ::GetTickCount64();
    if (saidAt != 0 && now - saidAt < kSayEveryMs) return;
    saidAt = now;
    coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
}

// A hint about the menu's right. Until the host's first bits arrive the refusal is silent: the host has said nothing yet.
void SayAboutMenu(const char* line) {
    if (LG::AppliedSerial() != coop::net::session_serial::Current()) return;
    Say(line, g_saidMenu);
}

void SayMenuOff() { SayAboutMenu(l10n::T("The host has turned the Sandbox menu off.")); }

// The game's own cheat gate, which both of its key handlers ask before they open a menu.
bool GameAllowsCheats() {
    bool allowed = false;
    return ue_wrap::game_mode::CheatsAllowed(allowed) && allowed;
}

// The spawn menu's handler opens nothing while another interface is up or the cheat gate is shut: there is then nothing
// to refuse and nothing to say (mainPlayer.cpp, Label_12077).
sg::Verdict OnMenuKey(const sg::Call& c) {
    if (!Refused() || ue_wrap::spawn_menu::InterfaceUp(c.object) || !GameAllowsCheats() || Broken("key"))
        return sg::Verdict::Run;
    Count(Route::MenuKey);
    SayMenuOff();
    UE_LOGI("sandbox_gate: the spawn menu's key is refused");
    return sg::Verdict::Cancel;
}

// The cheat menu stays shut for every client, whatever the game's own gate says: most of its buttons change only this
// player's own copy of the world. The hint is said only where that gate is open.
sg::Verdict OnCheatKey(const sg::Call&) {
    if (!ClientSession() || Broken("cheatkey")) return sg::Verdict::Run;
    Count(Route::CheatKey);
    if (GameAllowsCheats()) Say(l10n::T("The cheat menu works only for the host in co-op."), g_saidCheat);
    UE_LOGI("sandbox_gate: the cheat menu's key is refused");
    return sg::Verdict::Cancel;
}

// The two tools whose use the host judges by their own nodes (coop/props/remover_request, prop_tool_flags), so a player
// without the menu still holds them.
bool JudgedByTheHost(void* toolClass) {
    return toolClass && (R::NameEquals(R::NameOf(toolClass), L"tool_remover_C") ||
                         R::NameEquals(R::NameOf(toolClass), L"tool_propProps_C"));
}

sg::Verdict OnGunUse(const sg::Call& c) {
    if (!Refused() || Broken("gun")) return sg::Verdict::Run;
    ue_wrap::toolgun::PressTools tools;
    if (!ue_wrap::toolgun::ReadPressTools(c.object, tools)) {
        if (!g_saidNoTool) {
            g_saidNoTool = true;
            UE_LOGW("sandbox_gate: the toolgun's active tool does not read -- its use is left to run (said once)");
        }
        return sg::Verdict::Run;
    }
    if (JudgedByTheHost(tools.picked) && (!tools.pending || JudgedByTheHost(tools.pending))) return sg::Verdict::Run;
    Count(Route::Gun);
    SayAboutMenu(l10n::T("The host has not given you the Sandbox menu."));
    UE_LOGI("sandbox_gate: the toolgun's use is refused");
    return sg::Verdict::Cancel;
}

struct Watch {
    const ue_wrap::facts::Function& row;
    int tag;
    sg::PreFn pre;
};
const Watch kWatches[] = {
    {kRowMenuKey, kTagMenuKey, &OnMenuKey},
    {kRowCheatKey, kTagCheatKey, &OnCheatKey},
    {kRowGunPrimary, kTagGunPrimary, &OnGunUse},
    {kRowGunSecondary, kTagGunSecondary, &OnGunUse},
};

// The host's bits changed and this player is without the right: the listeners are told, and a menu that is up is closed
// by them, also while its search box holds the keyboard.
void OnBits(uint32_t, uint32_t) {
    if (!g_armed || !Refused() || Broken("close")) return;
    const bool up = ue_wrap::spawn_menu::Visible();   // read before the listeners close it
    menuRightGone.Call();
    if (!up) return;
    Count(Route::Close);
    SayMenuOff();
    UE_LOGI("sandbox_gate: the open spawn menu is closed -- the right is gone");
}

}  // namespace

subscription::SubscriberList<> menuRightGone{"sandbox_gate menu right gone"};

void Install(coop::net::Session* session) {
    if (g_armed || !session || !session->running() || session->role() != coop::net::Role::Client) return;
    g_session = session;
    g_armed = true;
    // One slot of the observer list for the whole module; a function added again is kept once.
    LG::AddBitsObserver(&OnBits);
    for (const Watch& w : kWatches)
        if (!sg::WatchName(w.row, w.tag, w.pre, nullptr))
            UE_LOGE("sandbox_gate: the watch on %ls::%ls was refused -- a player without the right keeps that route",
                    w.row.Class(), w.row.Name());
    UE_LOGI("sandbox_gate: armed for this client session");
}

void OnDisconnect() {
    if (!g_armed) return;
    for (const Watch& w : kWatches) sg::UnwatchName(w.row, w.tag, w.pre, nullptr);
    g_armed = false;
    g_session = nullptr;
    g_saidMenu = g_saidCheat = 0;
    g_saidNoTool = false;
    for (uint32_t& n : g_refusals) n = 0;
}

uint32_t Refusals(Route route) { return g_refusals[static_cast<size_t>(route)]; }

sg::Verdict OnMenuClick() {
    if (!Refused() || Broken("click")) return sg::Verdict::Run;
    Count(Route::Click);
    SayMenuOff();
    UE_LOGI("sandbox_gate: the spawn menu's click is refused");
    return sg::Verdict::Cancel;
}

}  // namespace coop::cheats::sandbox_gate
