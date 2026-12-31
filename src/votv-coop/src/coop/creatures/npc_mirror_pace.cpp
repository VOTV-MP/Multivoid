// coop/creatures/npc_mirror_pace.cpp -- see coop/creatures/npc_mirror_pace.h.

#include "coop/creatures/npc_mirror_pace.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <chrono>
#include <cmath>

namespace coop::npc_mirror_pace {
namespace {

uint32_t g_frame = 0;
bool g_haveView = false;
ue_wrap::FVector g_eye{};
float g_near2 = 0.f, g_far2 = 0.f;   // the two distances squared, longer by the zoom
uint32_t g_watched = 0;   // 0: none
Counts g_counts;
std::chrono::steady_clock::time_point g_began{};

// The drill's red arm: every copy is moved every frame.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::npc_pace_off);
    return off;
}

// The drill's second red arm: the pace is measured from this player's body, and a zoom counts for nothing.
bool FromBody() {
    static const bool fromBody = coop::config::ResolveFlag(coop::config_registry::rows::npc_pace_from_body);
    return fromBody;
}

uint32_t EveryFor(const ue_wrap::FVector& at) {
    if (!g_haveView || Off()) return 1;
    const float dx = at.X - g_eye.X, dy = at.Y - g_eye.Y, dz = at.Z - g_eye.Z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    return d2 <= g_near2 ? 1 : d2 <= g_far2 ? 2 : 4;
}

}  // namespace

void BeginFrame() {
    ++g_frame;
    float fov = 0.f;
    g_haveView = ue_wrap::engine::TryGetView(g_eye, fov) && fov > 1.f && fov < 179.f;
    if (g_haveView) {
        // A view of 90 degrees or wider shows a thing at its own distance; a narrower one, nearer by this much.
        constexpr float kHalfToRad = 3.14159265f / 360.f;
        const float t = std::tan(fov * kHalfToRad), nearer = t < 1.f ? t * t : 1.f;
        g_near2 = kNearCm * kNearCm / nearer;
        g_far2 = kFarCm * kFarCm / nearer;
    }
    if (FromBody()) {
        void* const body = coop::players::Registry::Get().Local();
        g_haveView = body && ue_wrap::engine::TryGetActorLocation(body, g_eye);
        g_near2 = kNearCm * kNearCm;
        g_far2 = kFarCm * kFarCm;
    }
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
