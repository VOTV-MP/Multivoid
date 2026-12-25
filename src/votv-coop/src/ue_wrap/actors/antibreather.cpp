// ue_wrap/actors/antibreather.cpp -- see ue_wrap/actors/antibreather.h.

#include "ue_wrap/actors/antibreather.h"

#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/game_mode.h"

#include <cstdint>

namespace ue_wrap::antibreather {
namespace {

namespace R = reflection;

R::InstanceOffset g_pup{L"pup"};

bool ShowPup(void* antibreather) {
    const int32_t off = g_pup.Of(antibreather);
    void* const pup = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(antibreather) + off)
                               : nullptr;
    return pup && R::IsLive(pup) && ue_wrap::engine::SetComponentVisible(pup);
}

}  // namespace

bool ApplyBeginPlayPresentation(void* antibreather) {
    if (!antibreather || !R::IsLive(antibreather)) return false;
    bool ran = true;
    if (!ue_wrap::kismet_timer::Set(antibreather, L"checkVisible", 0.25f, true)) {
        ran = false;
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("antibreather: the checkVisible timer was not armed -- the copy counts no event");
        }
    }
    if (ue_wrap::game_mode::ReadLocal() == ue_wrap::game_mode::kHalloween && !ShowPup(antibreather)) {
        ran = false;
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("antibreather: the Halloween pumpkin was not shown on the copy");
        }
    }
    return ran;
}

}  // namespace ue_wrap::antibreather
