#include "coop/dev/force_weather.h"

#include "coop/dev/dev_gate.h"
#include "coop/cheats/world_cheats.h"
#include "coop/net/protocol.h"
#include "coop/world/weather_rain.h"
#include "ue_wrap/core/log.h"

namespace coop::dev::force_weather {

void SetSnow(bool on) {
    if (!coop::cheats::world_cheats::On()) {
        coop::cheats::world_cheats::Refuse("the snow");
        return;
    }
    if (!coop::dev_gate::Allowed()) {
        UE_LOGI("force_weather: SetSnow ignored -- the weather is the host's in a session");
        return;
    }
    if (!coop::weather_rain::DebugForceSnow(on)) {
        UE_LOGW("force_weather: DebugForceSnow(%d) failed -- cycle not yet live or UFunction unresolved", on ? 1 : 0);
        return;
    }
    UE_LOGI("force_weather: snow set to %d (intComs_triggerSnow; a session's host broadcasts it)", on ? 1 : 0);
}

bool IsSnowOn() {
    void* const cycle = coop::weather_rain::Cycle();
    if (!cycle) return false;
    coop::net::WeatherStatePayload now{};
    coop::weather_rain::ReadState(cycle, now);
    return (now.flags & coop::net::weather_flags::kIsSnow) != 0;
}

}  // namespace coop::dev::force_weather
