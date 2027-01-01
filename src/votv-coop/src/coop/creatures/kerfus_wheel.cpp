// coop/creatures/kerfus_wheel.cpp -- see coop/creatures/kerfus_wheel.h.

#include "coop/creatures/kerfus_wheel.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <string>

namespace coop::kerfus_wheel {
namespace {

constexpr float kFarCm = 60.f;  // the constraint holds a rolling wheel well inside this

unsigned g_seated = 0;

}  // namespace

bool Is(Red arm) {
    static const Red s_arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::kerfus_wheel_red);
        return v == "hold" ? Red::Hold : v == "seat" ? Red::Seat : Red::Off;
    }();
    return s_arm == arm;
}

void OnTick(void* kerfus) {
    if (!kerfus || Is(Red::Seat)) return;
    void* const me = coop::players::Registry::Get().Local();
    if (me && ue_wrap::engine::IsMainPlayerGrabbing(me, kerfus)) return;  // the hand drags it: the game's own physics
    if (!ue_wrap::kerfus::SeatWheel(kerfus, kFarCm)) return;
    if (++g_seated <= 3 || g_seated % 100 == 0)
        UE_LOGI("kerfus_wheel: a wheel left behind was set back on its Kerfus %p (#%u)", kerfus, g_seated);
}

}  // namespace coop::kerfus_wheel
