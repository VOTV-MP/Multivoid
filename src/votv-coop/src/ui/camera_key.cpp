// ui/camera_key.cpp -- see ui/camera_key.h.

#include "ui/camera_key.h"

#include "coop/cheats/world_cheats.h"
#include "coop/dev/freecam.h"
#include "coop/input/input_owner.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/mod_keys.h"

#include <cstdint>

namespace ui::camera_key {

bool OnPress(unsigned vk) {
    namespace IO = coop::input::input_owner;
    namespace MK = ui::mod_keys;
    // The questions below call into the game from the window procedure, between two dispatches: no task posted to the game
    // thread may run inside one of them.
    const ue_wrap::game_thread::DrainHold hold;
    if (!coop::cheats::world_cheats::On() ||
        !coop::session::local_grants::Has(coop::permissions::grants::Projected::Freecam))
        return false;
    const auto key = static_cast<uint16_t>(MK::CameraVk());
    if (MK::FunctionOnKey(key, 0, MK::Function::Freecam) != MK::Function::Freecam) return false;
    // Home moves the caret in a text field, the game's or ours.
    if (IO::OverlayOwnsText() || IO::TextFieldTakes(vk)) return false;
    UE_LOGI("camera_key: %s -- the free camera turns %s", MK::KeyShortName(key).c_str(),
            coop::dev::freecam::IsActive() ? "off" : "on");
    coop::dev::freecam::SetActive(!coop::dev::freecam::IsActive());
    return true;
}

}  // namespace ui::camera_key
