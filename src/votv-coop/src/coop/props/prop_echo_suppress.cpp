// coop/props/prop_echo_suppress.cpp -- see header for design.

#include "coop/props/prop_echo_suppress.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace coop::prop_echo_suppress {
namespace {

namespace R = ue_wrap::reflection;

// A marked actor's SlotId, by slot index. A later mark of the same slot, its successor's, replaces the
// entry; the entries whose slot no longer holds that serial are dead and are pruned whenever the set
// has doubled since the last prune, so a set of N live marks costs O(1) per mark over time.
constexpr size_t kPruneFloor = 256;
struct MarkSet {
    std::unordered_map<int32_t, R::SlotId> byIndex;
    size_t pruneAt = kPruneFloor;
};
MarkSet g_mirrorSpawns;
MarkSet g_incomingDestroys;

void Prune(MarkSet& m) {
    for (auto it = m.byIndex.begin(); it != m.byIndex.end();)
        it = R::IsSlotStill(R::ObjectAt(it->first), it->second) ? std::next(it) : m.byIndex.erase(it);
    m.pruneAt = std::max(kPruneFloor, 2 * m.byIndex.size());
}

void Mark(MarkSet& m, void* actor) {
    if (!actor) return;
    const R::SlotId slot = R::SlotOf(actor);
    if (slot.serial == 0) return;  // not an object the array maps
    if (m.byIndex.size() >= m.pruneAt) Prune(m);
    m.byIndex[slot.index] = slot;
}

// Deliberately no kill-flag test: the destroy seam asks while the actor it destroys is already
// marked for death, and it is still the same object until the purge resets its slot's serial.
bool Has(const MarkSet& m, void* actor) {
    if (!actor) return false;
    const auto it = m.byIndex.find(R::SlotIndexOf(actor));
    return it != m.byIndex.end() && R::IsSlotStill(actor, it->second);
}

// Mirror-spawn re-entrancy depth (see header). Game-thread-only; a plain int because the wrapped
// BeginDeferred call dispatches synchronously on the same thread (nested scopes are fine -- depth
// counts).
int g_mirrorSpawnDepth = 0;

}  // namespace

void MarkMirrorSpawn(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_echo_suppress::MarkMirrorSpawn");
    Mark(g_mirrorSpawns, actor);
}

bool IsMirrorSpawn(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_echo_suppress::IsMirrorSpawn");
    return Has(g_mirrorSpawns, actor);
}

void MarkIncomingDestroy(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_echo_suppress::MarkIncomingDestroy");
    Mark(g_incomingDestroys, actor);
}

bool IsIncomingDestroy(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_echo_suppress::IsIncomingDestroy");
    return Has(g_incomingDestroys, actor);
}

ScopedMirrorSpawn::ScopedMirrorSpawn()  { ++g_mirrorSpawnDepth; }
ScopedMirrorSpawn::~ScopedMirrorSpawn() { --g_mirrorSpawnDepth; }
bool InMirrorSpawnScope()               { return g_mirrorSpawnDepth > 0; }

}  // namespace coop::prop_echo_suppress
