// coop/creatures/wasp_hunt.cpp -- see coop/creatures/wasp_hunt.h.

#include "coop/creatures/wasp_hunt.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // wasp_red: the wasp drill's host reds
#include "coop/creatures/served_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"

#include <cmath>
#include <cstring>
#include <string>

namespace coop::wasp_hunt {
namespace {

namespace SP = coop::served_player;

constexpr float kLifeMax = 60.f;  // the game gives a swarm 30 s at most (a broken nest's)

ue_wrap::reflection::InstanceOffset g_life(L"lifespan");

void* g_devNest = nullptr;  // [dev] the drill's nest: compared, never read
uint32_t g_devLooks = 0;

// [dev] wasp_red: the one of the three the drill's host leaves undone.
bool Red(const char* which) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::wasp_red);
    return red == which;
}

void Serve(void* actor, const char* what) {
    if (SP::ServedSlot(actor) == SP::kNearestSlot) return;
    const bool ok = SP::ServeNearest(actor, SP::kPlayerCharacter);
    static bool saidOk = false, saidNot = false;
    bool& said = ok ? saidOk : saidNot;
    if (said) return;
    said = true;
    if (ok) UE_LOGI("wasp_hunt: a %s reads the player nearest it (said once)", what);
    else UE_LOGW("wasp_hunt: a %s could not be served (the seam is not ready or this is no host); it reads the host "
                 "(said once)", what);
}

}  // namespace

void OnNestLooks(void* nest) {
    if (!nest) return;
    if (nest == g_devNest) ++g_devLooks;
    if (!Red("nest")) Serve(nest, "wasp nest");
}

void OnSwarmBorn(void* swarm) {
    if (swarm && !Red("swarm")) Serve(swarm, "wasp swarm");
}

bool ReadBirth(void* swarm, uint8_t* out) {
    const int32_t off = swarm && !Red("life") ? g_life.Of(swarm) : -1;
    if (off < 0) return false;
    std::memcpy(out, static_cast<const uint8_t*>(swarm) + off, kBirthBytes);
    return true;
}

bool SeedBirth(void* copy, const uint8_t* birth, uint8_t len) {
    if (!copy || len != kBirthBytes) return false;
    float life = 0.f;
    std::memcpy(&life, birth, sizeof(life));
    const int32_t off = std::isfinite(life) && life > 0.f && life <= kLifeMax ? g_life.Of(copy) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(copy) + off, &life, sizeof(life));
    return true;
}

void DevCountLooksOf(void* nest) {
    g_devNest = nest;
    g_devLooks = 0;
}

uint32_t DevLooks() { return g_devLooks; }

}  // namespace coop::wasp_hunt
