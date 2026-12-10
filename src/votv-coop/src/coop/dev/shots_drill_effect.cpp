// coop/dev/shots_drill_effect.cpp -- see coop/dev/shots_drill.h. What the effect arms (hosted_cook, hosted_zerog, hosted_disint,
// coop/shots/shot_effect.h) judge on a client: the mirror of the prop the host staged, the shooter's own refused effect, and the
// watcher's look.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/mirror_managers.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/component_template.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace SH = coop::shots;
namespace E  = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

}  // namespace

// An effect arm's target on this peer: the mirror of the prop the host staged, by its class, the only one the drill makes. Null
// until it has bound here.
void* PropMirrorOf(const Spec& sp) {
    static std::vector<coop::element::Prop*> scratch;
    coop::element::PropMirrors().Snapshot(scratch);
    for (coop::element::Prop* p : scratch) {
        void* actor = p ? p->LiveActor() : nullptr;
        if (actor && ue_wrap::reflection::ClassNameOf(actor) == sp.targetClass) return actor;
    }
    return nullptr;
}

// An effect arm's target as the shooter aims at it: the centre of the mirror's bounds, read once the mirror is bound.
bool FindPropTarget(const Spec& sp, Vec& aim) {
    void* actor = PropMirrorOf(sp);
    Vec   origin{}, extent{};
    if (!actor || !E::GetActorBounds(actor, true, origin, extent)) return false;
    aim = origin;
    return true;
}

// What an effect arm's own use did on this client, read when the host is done: its own effect was refused once per use (counted
// per row), and the mirror of the target holds none of the row's component. Null when sound, else the FAIL's text.
const char* EffectShooterFault(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    const SH::Row* row = SH::FindRow(sp.rowId);
    if (!row || row->hosted != SH::HostedMode::Effect || !row->effect || sp.refuses || sp.rowId >= SH::kRowIdSpace) return nullptr;
    const uint64_t refused = now.effectRefusedBy[sp.rowId] - base.effectRefusedBy[sp.rowId];
    if (refused != static_cast<uint64_t>(sp.shots)) {
        std::snprintf(text, n, "the item's own effect was refused %llu time(s) for %d use(s)", U(refused), sp.shots);
        return text;
    }
    void* mirror = sp.targetClass ? PropMirrorOf(sp) : nullptr;
    if (row->effect->kind == SH::EffectKind::AddComponent && mirror &&
        ue_wrap::component_template::Has(mirror, row->effect->componentClass) == ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "the target's mirror here carries %ls: the item's own add ran", row->effect->componentClass);
        return text;
    }
    return nullptr;
}

// An effect row with a look (the zero-g gun's): the look follows the cue on the one stream, and the copy takes the emitter alone,
// never the component (a copy follows the host's stream).
LookState EffectLookCheck(const Spec& sp, const SH::LaneCounters& c, const SH::LaneCounters& b, char* text, size_t n) {
    const SH::Row* effectRow = SH::FindRow(sp.rowId);
    if (!effectRow || effectRow->hosted != SH::HostedMode::Effect || !effectRow->effect || !effectRow->effect->lookEmitter)
        return LookState::Ok;
    const uint64_t shots = static_cast<uint64_t>(sp.shots);
    if (c.effectLookDropped > b.effectLookDropped) {
        std::snprintf(text, n, "%llu look(s) were dropped here (%s)", U(c.effectLookDropped - b.effectLookDropped), RisenReason(c, b));
        return LookState::Fail;
    }
    if (c.effectLookTaken - b.effectLookTaken < shots) return LookState::Wait;
    void* mirror = PropMirrorOf(sp);
    if (mirror && ue_wrap::component_template::Has(mirror, effectRow->effect->componentClass) ==
                      ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "this copy carries %ls: the look must be the emitter alone", effectRow->effect->componentClass);
        return LookState::Fail;
    }
    return LookState::Ok;
}

}  // namespace coop::dev::shots_drill::detail
