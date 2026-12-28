// coop/creatures/npc_mirror_pace.cpp -- see coop/creatures/npc_mirror_pace.h.

#include "coop/creatures/npc_mirror_pace.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/engine/engine.h"

#include <chrono>

namespace coop::npc_mirror_pace {
namespace {

uint32_t g_frame = 0;
bool g_haveMe = false;
ue_wrap::FVector g_me{};
uint32_t g_watched = 0;   // 0: none
Counts g_counts;
std::chrono::steady_clock::time_point g_began{};

// The drill's red arm: every copy is moved every frame.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::npc_pace_off);
    return off;
}

uint32_t EveryFor(const ue_wrap::FVector& at) {
    if (!g_haveMe || Off()) return 1;
    const float dx = at.X - g_me.X, dy = at.Y - g_me.Y, dz = at.Z - g_me.Z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    return d2 <= kNearCm * kNearCm ? 1 : d2 <= kFarCm * kFarCm ? 2 : 4;
}

}  // namespace

void BeginFrame() {
    ++g_frame;
    void* const local = coop::players::Registry::Get().Local();
    g_haveMe = local && ue_wrap::engine::TryGetActorLocation(local, g_me);
    if (g_watched) g_began = std::chrono::steady_clock::now();
}

void EndFrame() {
    if (!g_watched) return;
    g_counts.copiesUs += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_began).count());
}

bool Due(uint32_t id, const ue_wrap::FVector& target) {
    const bool due = (g_frame + id) % EveryFor(target) == 0;
    if (id == g_watched && g_watched) {
        ++g_counts.offered;
        if (due) ++g_counts.due;
    }
    return due;
}

void Watch(uint32_t id) {
    g_watched = id;
    g_counts = {};
}

Counts Watched() { return g_counts; }

}  // namespace coop::npc_mirror_pace
