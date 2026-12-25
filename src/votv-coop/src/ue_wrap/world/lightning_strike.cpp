// ue_wrap/world/lightning_strike.cpp -- see ue_wrap/world/lightning_strike.h.

#include "ue_wrap/world/lightning_strike.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::lightning_strike {
namespace {

namespace R = reflection;

// The switches' places are the gamemode class's layout, the same in every world, so they are found once.
struct Switch {
    const wchar_t* name;
    int32_t off;
    uint8_t mask;
};
Switch g_switches[] = {{L"debugLight_noEnvDamage", -1, 0}, {L"debugLight_noExplosion", -1, 0}};
bool g_asked = false;
bool g_resolved = false;

bool Resolve(void* gamemode) {
    if (g_asked) return g_resolved;
    g_asked = true;
    g_resolved = true;
    for (Switch& s : g_switches) {
        if (!R::FindBoolProperty(R::ClassOf(gamemode), s.name, s.off, s.mask)) {
            UE_LOGE("lightning_strike: mainGamemode_C.%ls did not resolve", s.name);
            g_resolved = false;
        }
    }
    return g_resolved;
}

}  // namespace

bool SwitchOffWorldEffects() {
    void* const gamemode = world_singleton::Gamemode();
    if (!gamemode || !Resolve(gamemode)) return false;
    for (const Switch& s : g_switches) *(static_cast<uint8_t*>(gamemode) + s.off) |= s.mask;
    return true;
}

bool ReadLocation(void* strike, FVector& out) { return strike && engine::TryGetActorLocation(strike, out); }

}  // namespace ue_wrap::lightning_strike
