// ui/services_turn_on.cpp -- see ui/services_turn_on.h.

#include "ui/services_turn_on.h"

#include "l10n/mark.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/turn_on_drill.h"   // the drill's arms of the press
#include "ue_wrap/core/log.h"

namespace ui::services_turn_on {

const char* Press() {
    UE_LOGI("services_turn_on: the player turns Master server and relay on");
    if (coop::dev::turn_on_drill::PressWritesNothing()) {
        UE_LOGW("services_turn_on: the write is left out by turn_on_red");
        return nullptr;
    }
    coop::config::SetResult result = coop::config::SetValue(::coop::config_registry::rows::net_online_services, "1");
    // The drill's held arm: the file is written, and the press is answered as if it had not been.
    if (result == coop::config::SetResult::Saved && coop::dev::turn_on_drill::PressHeld())
        result = coop::config::SetResult::HeldNotSaved;
    switch (result) {
    case coop::config::SetResult::Saved:
        return nullptr;
    case coop::config::SetResult::HeldNotSaved:
        return L10N_MARK("Master server and relay are on until you close the game: the settings file could not be written.");
    case coop::config::SetResult::Refused:
        break;
    }
    UE_LOGW("services_turn_on: Master server and relay could not be turned on");
    return L10N_MARK("Could not turn on Master server and relay. Join by IP still works, and so does hosting with Port "
                     "forwarding (UDP) with Show in the server browser unticked.");
}

}  // namespace ui::services_turn_on
