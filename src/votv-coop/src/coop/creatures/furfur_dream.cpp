// coop/creatures/furfur_dream.cpp -- see coop/creatures/furfur_dream.h.

#include "coop/creatures/furfur_dream.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::furfur_dream {
namespace {

constexpr float kDreamCm = 5000.f;  // processDream's sphere for a wendigoDreamer about the camera

bool g_pending = false;
ue_wrap::FVector g_at{};

}  // namespace

void Note(const ue_wrap::FVector& at) {
    g_pending = true;
    g_at = at;
}

void* TakeDream() {
    if (!g_pending) return nullptr;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    const bool read = me && ue_wrap::engine::TryGetActorLocation(me, at);
    const float dx = at.X - g_at.X, dy = at.Y - g_at.Y, dz = at.Z - g_at.Z;
    if (!read || dx * dx + dy * dy + dz * dz > kDreamCm * kDreamCm) {
        UE_LOGI("furfur_dream: this player is past 50 m of where it saw the Furfur -- the game picks the dream");
        return nullptr;
    }
    void* const dream = ue_wrap::reflection::FindClass(L"dream_wend_C");
    g_pending = false;
    UE_LOGI("furfur_dream: this player saw the Furfur -- its nightmare is the Furfur's dream (%d)", dream ? 1 : 0);
    return dream;
}

void OnDisconnect() { g_pending = false; }

}  // namespace coop::furfur_dream
