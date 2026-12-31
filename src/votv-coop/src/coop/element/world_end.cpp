// coop/element/world_end.cpp -- see coop/element/world_end.h.

#include "coop/element/world_end.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/props/prop_element_tracker.h"  // RetireDeadLocal
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <vector>

namespace coop::element::world_end {
namespace {

namespace WI = ue_wrap::world_identity;

void OnWorldChange() noexcept {
    // [dev] element_world_end_off: the ask-stuck drill's red keeps the ended world's rows.
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::element_world_end_off);
    if (off) return;
    // Mid-travel no world is named and no row can be judged; the change that names one judges them.
    void* const world = WI::CurrentWorld();
    if (!world) return;
    std::vector<Registry::ActorIdPair> rows;
    Registry::Get().SnapshotActorsByType(ElementType::Prop, rows);
    size_t gone = 0;
    for (const Registry::ActorIdPair& row : rows) {
        if (row.mirror) continue;
        // A world that began play before this refresh may have enrolled its props already: those stay.
        if (row.Live() && WI::WorldOf(row.actor) == world) continue;
        if (coop::prop_element_tracker::RetireDeadLocal(row.id, row.actor, row.slot).taken) ++gone;
    }
    // The rows are parked, never freed here: this runs inside whichever reference check first saw the new world, with
    // code above it that may hold one. A session's tick frees them ahead of its first message (net_pump::Tick).
    if (gone) UE_LOGI("element: the world ended -- %zu local prop row(s) retired", gone);
}

}  // namespace

void Install() { WI::AddWorldChangeListener(&OnWorldChange); }

}  // namespace coop::element::world_end
