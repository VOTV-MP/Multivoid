// coop/dev/dish_server_drill_buttons.cpp -- the settings screen's buttons as the drill presses them: see
// dish_server_drill_repair.h. The screen is opened as a player opens it, the pause menu by the Escape event and its
// Settings button by a posted click; a button of the screen is pressed through the handler its slot's click calls,
// ui_settings_C::specialUse_buttonPressed.

#include "dish_server_drill_repair.h"

#include "drill_turns.h"               // OnGT and Poll (src-local)
#include "mod_settings_drill_detail.h"  // the pause menu's Escape and resume (src-local)

#include "coop/dev/posted_click.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/join_cover.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"

#include <cstring>
#include <string>

namespace coop::dev::dish_server_drill::repair {
namespace {

namespace NS = ui::native_screen;
namespace PA = coop::dev::mod_settings_drill::detail::pause;
namespace PC = coop::dev::posted_click;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace U  = ue_wrap::umg;

void* SettingsButton() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    return menu ? NS::DonorField(menu, L"button_Settings") : nullptr;
}

// The settings screen, once the pause menu's page switcher holds it active.
bool Shown() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const screen = menu ? NS::DonorField(menu, L"umg_settings") : nullptr;
    void* const switcher = menu ? NS::DonorField(menu, L"switcher_widgets") : nullptr;
    const auto index = switcher ? U::SwitcherIndex(switcher) : std::nullopt;
    return screen && index && U::ChildAt(switcher, *index) == screen;
}

// The posted click on the pause menu's Settings button, a step a tick. False with `why`.
bool ClickSettings(std::string& why) {
    enum class Step { Aim, Down, Up, Done };
    Step step = Step::Aim;
    PC::Aim aim;
    const bool done = TU::Poll("the pause menu's Settings button to take the click", 60, [&] {
        void* const button = SettingsButton();
        if (!button) return false;
        switch (step) {
        case Step::Aim:
            switch (PC::AimAtWidget(aim, button)) {
            case PC::Aimed::On:       step = Step::Down; return false;
            case PC::Aimed::NoWindow: why = "the game window was not found to post to"; return true;
            case PC::Aimed::Covered:  why = PC::kCoveredText; return true;
            case PC::Aimed::Wait:     return false;
            }
            return false;
        case Step::Down:
            switch (PC::PostDown(aim, button)) {
            case PC::Pressed::Sent:     step = Step::Up; return false;
            case PC::Pressed::Moved:    step = Step::Aim; return false;
            case PC::Pressed::NoWindow: why = "the game window was not found to post to"; return true;
            }
            return false;
        case Step::Up:
            switch (PC::AwaitPress(aim, button, "the pause menu's Settings button")) {
            case PC::Landing::Wait:   return false;
            case PC::Landing::Lost:   step = Step::Aim; return false;
            case PC::Landing::GaveUp: why = PC::kNeverPressedText; return true;
            case PC::Landing::Landed: break;
            }
            if (!PC::PostUp(aim)) {
                why = "the game window was not found to post to";
                return true;
            }
            step = Step::Done;
            return false;
        case Step::Done:
            return Shown();
        }
        return false;
    });
    TU::OnGT([] { PC::Release(); });
    if (!done && why.empty()) why = "the settings screen was not shown by the click";
    return done && why.empty();
}

}  // namespace

bool OpenSettings(std::string& why) {
    why.clear();
    if (!TU::Poll("the player, the pause menu and the join's cover gone", 120, [] {
            return !ui::join_cover::Up() && coop::players::Registry::Get().Local() && ue_wrap::ui_menu::PauseMenu();
        })) {
        why = "the player or the pause menu never came";
        return false;
    }
    bool sent = false;
    TU::OnGT([&] { sent = PA::SendEscape(); });
    if (!sent || !TU::Poll("the pause menu open", 30, [] { return ui::pause_menu_state::IsPauseMenuOpen(); })) {
        why = "the pause menu did not open on the player's Escape event";
        return false;
    }
    // The pause menu keeps its page: after a first visit it opens on the settings screen, which covers the button.
    bool shown = false;
    TU::OnGT([&] { shown = Shown(); });
    return shown || ClickSettings(why);
}

bool Press(const char* specialCase) {
    // The delete of unfinished walls stands in a slot the screen names for something else.
    const char* const field = std::strcmp(specialCase, "deleteWalls") == 0 ? "deleteGhosts" : specialCase;
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const screen = menu ? NS::DonorField(menu, L"umg_settings") : nullptr;
    const std::wstring name(specialCase, specialCase + std::strlen(specialCase));
    const std::wstring slotField = L"setting_" + std::wstring(field, field + std::strlen(field));
    void* const slot = screen ? NS::DonorField(screen, slotField.c_str()) : nullptr;
    if (!slot) {
        UE_LOGW("%hs: the settings screen holds no slot setting_%hs", TU::Tag(), field);
        return false;
    }
    const int32_t off = R::FindPropertyOffset(R::ClassOf(slot), L"specialCase");
    R::FName held{};
    if (off >= 0) std::memcpy(&held, static_cast<uint8_t*>(slot) + off, sizeof(held));
    if (off < 0 || R::ToString(held) != name) {
        UE_LOGW("%hs: the slot setting_%hs holds another specialCase", TU::Tag(), field);
        return false;
    }
    ue_wrap::ParamFrame frame(R::FindFunction(R::ClassOf(screen), L"specialUse_buttonPressed"));
    const bool ran = frame.valid() && frame.Set<void*>(L"slot", slot) && ue_wrap::Call(screen, frame);
    UE_LOGI("%hs: pressed %hs (ran %d)", TU::Tag(), specialCase, ran ? 1 : 0);
    return ran;
}

void CloseSettings() {
    TU::OnGT([] { PA::Resume(); });
    TU::Poll("the pause menu closed", 10, [] { return !ui::pause_menu_state::IsPauseMenuOpen(); });
}

}  // namespace coop::dev::dish_server_drill::repair
