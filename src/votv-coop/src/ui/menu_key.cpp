// ui/menu_key.cpp -- see ui/menu_key.h.

#include "ui/menu_key.h"

#include "coop/cheats/world_cheats.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_message.h"
#include "coop/session/join_progress.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/chat/chat_bar.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_surface.h"
#include "ui/mod_keys.h"
#include "ui/pause_menu_state.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"

#include <cstdint>

namespace ui::menu_key {
namespace {

namespace HT = ui::host_tools::window;
namespace WI = ue_wrap::world_identity;

int         g_presses = 0;      // answered, game thread
const char* g_answer = "";      // the last answer
bool        g_skipDialog = false;
bool        g_takeAlways = false;   // dev red arm

// What a press would do where the player stands, asked before the press is taken and again when it is acted on.
enum class Act { CloseTools, CloseBrowser, CloseBar, OpenTools, OpenBrowser, Nothing };

struct Plan {
    Act         act = Act::Nothing;
    const char* why = "";   // of Nothing: the answer, in words for the log
};

Plan Nothing(const char* why) { return {Act::Nothing, why}; }

bool InGameplay() { return WI::CurrentWorldKind() == WI::WorldKind::Gameplay; }

// The key with no world in play: from the bare main menu only, through the door the Join a game line uses
// (ui/server_browser_surface), so what keeps that line away keeps the key away, except the player's setting that hides it.
Plan PlanMainMenu() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu) return Nothing("nothing: no menu stands yet");
    if (!coop::multiplayer_menu::IsInjectedInto(menu))
        return Nothing("nothing: not the main menu, or our part of it is not in yet");
    if (coop::join_progress::Active()) return Nothing("nothing: a join is in progress");
    if (const char* blocker = ue_wrap::ui_menu::MainPageBlocker(menu)) {
        UE_LOGI("menu_key: the main menu is not bare: %s", blocker);
        return Nothing("nothing: the main menu is not bare");
    }
    return {Act::OpenBrowser};
}

Plan PlanNow() {
    if (HT::IsOpen()) return {Act::CloseTools};
    if (ui::server_browser_surface::IsOpen()) {
        // A password box or a notice over the browser is answered first.
        if (!g_skipDialog && ui::native_surface::ModalShown()) return Nothing(kAnswerDialog);
        return {Act::CloseBrowser};
    }
    // In a world the key is the cheat menu's: with cheats off it is the game's, and it gives way to every other key of ours.
    if (InGameplay()) {
        namespace MK = ui::mod_keys;
        if (!coop::cheats::world_cheats::On()) return Nothing(kAnswerCheatsOff);
        const auto key = static_cast<uint16_t>(MK::CheatMenuVk());
        if (MK::FunctionOnKey(key, 0, MK::Function::CheatMenu) != MK::Function::CheatMenu)
            return Nothing("nothing: another function of the mod holds the cheat menu's key");
        if (!HT::HasContent()) return Nothing(kAnswerNoContent);
    }
    if (ui::chat_bar::IsOpen()) return {Act::CloseBar};
    if (!g_skipDialog && (ui::native_surface::ModalShown() || coop::input::input_owner::CoverUp()))
        return Nothing(kAnswerDialog);
    if (ui::pause_menu_state::IsPauseMenuOpen()) return Nothing(kAnswerPause);
    switch (WI::CurrentWorldKind()) {
    case WI::WorldKind::Gameplay:   // the Tools window is the cheat menu
        return {Act::OpenTools};
    case WI::WorldKind::Other:
        return PlanMainMenu();
    default:
        return Nothing("nothing: the world is not known yet");
    }
}

// Whether the press is not ours to take: another window has the focus, or the key is being typed.
bool Typed(unsigned vk, bool ignoreForeground) {
    namespace IO = coop::input::input_owner;
    if (!ignoreForeground && !IO::IsForeground()) return true;
    // A window of ours, and any menu, holds the game's focus with no field being typed in: only a focused field has the key
    // there.
    if (HT::IsOpen() || ui::server_browser_surface::IsOpen() || WI::CurrentWorldKind() != WI::WorldKind::Gameplay)
        return IO::TextFieldTakes(vk);
    return !IO::KeyFreeOfTextOwner(vk);
}

// Whether `vk` is a key that listens where the player stands: in a gameplay world the cheat menu's, in another the
// server list's; with the world not known yet both are heard and answered.
bool ListensHere(unsigned vk) {
    namespace keys = coop::input::key_message;
    const WI::WorldKind kind = WI::CurrentWorldKind();
    const int pressed = static_cast<int>(vk);
    if (kind != WI::WorldKind::Other && keys::Names(static_cast<int>(ui::mod_keys::CheatMenuVk()), pressed)) return true;
    return kind != WI::WorldKind::Gameplay && keys::Names(static_cast<int>(ui::mod_keys::MenuVk()), pressed);
}

void Say(const char* answer) {
    ++g_presses;
    g_answer = answer;
    const unsigned here = InGameplay() ? ui::mod_keys::CheatMenuVk() : ui::mod_keys::MenuVk();
    UE_LOGI("menu_key: %s -- %s", ui::mod_keys::KeyShortName(static_cast<uint16_t>(here)).c_str(), answer);
}

}  // namespace

bool OnPress(unsigned vk, bool ignoreForeground) {
    // The questions below call into the game from the window procedure, between two dispatches: no task posted to the game
    // thread may run inside one of them.
    const ue_wrap::game_thread::DrainHold hold;
    if (!ListensHere(vk) || Typed(vk, ignoreForeground)) return false;   // the other place's key is the game's here
    const Plan plan = PlanNow();
    if (plan.act == Act::Nothing && !g_takeAlways) {   // the press goes on to the game
        Say(plan.why);
        return false;
    }
    ue_wrap::game_thread::Post([] { Judge(); });
    return true;
}

void Judge() {
    const Plan plan = PlanNow();
    switch (plan.act) {
    case Act::CloseTools:
        HT::Close("the menu key");
        Say("the Tools window closed");
        return;
    case Act::CloseBrowser:
        ui::server_browser_native::Close();
        Say("the server browser closed");
        return;
    case Act::CloseBar:
        // The bar's surface goes in a task posted before this one, so what stands now is judged after it.
        ui::chat_bar::Close();
        ue_wrap::game_thread::Post([] { Judge(); });
        return;
    case Act::OpenTools:
        HT::Open();
        Say(HT::IsOpen() ? "the Tools window opened" : "nothing: the Tools window did not open");
        return;
    case Act::OpenBrowser:
        ui::server_browser_surface::Open();
        Say("the server browser opened");
        return;
    case Act::Nothing:
        Say(plan.why);
        return;
    }
}

int DevPresses() { return g_presses; }
const char* DevAnswer() { return g_answer; }
void DevSkipDialog(bool on) { g_skipDialog = on; }
void DevTakeAlways(bool on) { g_takeAlways = on; }

}  // namespace ui::menu_key
