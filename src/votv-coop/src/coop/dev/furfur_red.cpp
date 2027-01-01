// coop/dev/furfur_red.cpp -- see coop/dev/furfur_red.h.

#include "coop/dev/furfur_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::furfur_red {
namespace {

Red Read() {
    static constexpr struct { const char* name; Red red; } kArms[] = {
        {"gaze_off", Red::GazeOff},       {"dream_all", Red::DreamAll},     {"dream_row_off", Red::DreamRowOff},
        {"haunt_off", Red::HauntOff},     {"state_one", Red::StateOne},     {"look_off", Red::LookOff},
        {"toilet_own", Red::ToiletOwn},   {"toilet_hour_off", Red::ToiletHourOff}, {"burner_off", Red::BurnerOff},
        {"letgo_off", Red::LetGoOff},
    };
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::furfur_red);
    for (const auto& a : kArms) {
        if (v != a.name) continue;
        UE_LOGW("furfur_red: red arm '%s' is on -- a part of the Furfur lane is broken on purpose", a.name);
        return a.red;
    }
    return Red::Off;
}

}  // namespace

bool Is(Red red) {
    static const Red set = Read();
    return set == red;
}

}  // namespace coop::dev::furfur_red
