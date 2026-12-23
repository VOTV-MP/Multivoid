#include "coop/dev/force_weather.h"

#include "coop/dev/dev_gate.h"
#include "coop/world/weather_rain.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::dev::force_weather {

namespace GT = ue_wrap::game_thread;

namespace {

// Toggle state. SetSnow flips this; the menu checkbox reads it via IsSnowOn.
// Default false (matches the cycle's initial isSnow=false).
std::atomic<bool> g_snowOn{false};

}  // namespace

void SetSnow(bool on) {
    if (!coop::dev_gate::Allowed()) {
        UE_LOGI("force_weather: SetSnow ignored -- the weather is the host's in a session");
        return;
    }
    g_snowOn.store(on, std::memory_order_release);
    GT::Post([on] {
        if (!coop::weather_rain::DebugForceSnow(on)) {
            UE_LOGW("force_weather: DebugForceSnow(%d) failed -- cycle not yet live "
                    "or UFunction unresolved", on ? 1 : 0);
        }
    });
    UE_LOGI("force_weather: snow set to %d (intComs_triggerSnow; a session's host broadcasts it)", on ? 1 : 0);
}

bool IsSnowOn() { return g_snowOn.load(std::memory_order_acquire); }

}  // namespace coop::dev::force_weather
