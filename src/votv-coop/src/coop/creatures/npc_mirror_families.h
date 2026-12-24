// coop/creatures/npc_mirror_families.h -- one row per creature family: what its mirror runs of its Blueprint, what is
// set up for it and what its install parks. Src-local, for the creature lanes; the rows are npc_mirror_families.cpp.
// Coop layer; game thread.

#pragma once

#include "coop/creatures/creature_show_table.h"  // AssetKind
#include "coop/element/element.h"                // ElementId

#include <cstddef>
#include <cstdint>

namespace ue_wrap::facts {
class Function;
}  // namespace ue_wrap::facts

namespace coop::npc_mirror_brain {

// A value of a creature's look that a viewer's animation, tick or eye reads and that a copy does not work out for
// itself: only refused entries write it, or the copy's own pick would differ. The host reads it and the copy writes it,
// at its place in the family's row.
struct Look {
    enum class Where : uint8_t { Actor, Anim, Mesh };  // the actor, its mesh's animation instance, or its mesh
    // Float crosses as the whole number above it, held inside min and max, so what is above zero stays above zero.
    // Asset crosses as the place, in the class's asset list (creature_show_table), of the asset the property holds.
    // ActorHidden and ActorSolid are the actor's own flags, its hidden one and whether its collision is on.
    // Timeline crosses as where the member timeline the property names stands while it runs, in ms, or -1 at rest;
    // it is told again when it starts or stops, as the copy's own timeline runs on by itself.
    enum class Kind : uint8_t { Bool, Int, ActorHidden, Float, Asset, ActorSolid, Timeline };
    Where where;
    const wchar_t* property;  // unused for ActorHidden and ActorSolid
    Kind kind;
    int32_t min, max;         // a value outside is never written
    const wchar_t* after;     // a plain function of the class, called on the actor after the write; null for none
    // What an Asset look holds; a value of another kind is never read or written.
    coop::creature_show_table::AssetKind asset = coop::creature_show_table::AssetKind::None;
};

// The longest place a Timeline look carries, ms.
inline constexpr int32_t kTimelineMaxMs = 600000;

struct Family {
    const wchar_t* cls;
    // The fact row of the class's event graph; null for a class whose brain is not parked.
    const ue_wrap::facts::Function* graph;
    // The entries of that graph which run on a marked mirror, as EntryPoint values.
    const int32_t* allowed;
    size_t         count;
    // The entries a lane replays on the mirror itself, through a ScopedEntryPass, which passes no other: the copy plays
    // what they show, so the host sends none of it.
    const int32_t* replayed;
    size_t         replayedCount;
    // Shows what the refused BeginPlay would have, false when a step did not run; null when there is nothing to show.
    // `adopted`: the mirror is a twin the client's own save loaded, whose BeginPlay ran whole (Origin::Adopted).
    bool (*setUp)(void* actor, bool adopted);
    // The install of a mirror, spawned or adopted, parks its actor tick unless the row keeps it; the movement tick is
    // always parked (ParkMirror).
    bool keepActorTick;
    // Armed on that installed mirror; null when there is nothing to arm.
    void (*onMirror)(coop::element::ElementId eid);
    // A lane of the family's own carries its lasting states, so the host reads no montage and no looping sound of it.
    bool ownStates = false;
    // The creature's look, at most kCreatureShowLooks values (coop/net/protocol.h); none for a family without one.
    const Look* looks = nullptr;
    size_t      lookCount = 0;
};

inline constexpr size_t kFamilyCount = 16;
extern const Family kFamilies[];  // kFamilyCount rows

// Resolve every row's class name to an FName; true once they all are. Install asks for it, and the lookups below ask
// for it themselves. Game thread.
bool ResolveClassNames();

// The row whose class name is the text `className`, for a caller holding a name rather than a class; null when none.
// Compares text, so a caller keeps the result. Game thread.
const Family* FamilyNamed(const wchar_t* className);

// Is `cls`, or a class above it, the class of `family`? The chain stops after 16 hops. Game thread.
bool ChainHasFamily(void* cls, const Family& family);

// The nearest row up `cls`'s chain, `cls` first, whose brain is parked (a row with a graph); null when none. The chain
// stops after 16 hops. Game thread.
const Family* ParkedFamilyOf(void* cls);

// The row of exactly `cls`, parked or not (a subclass is no row's); null when none. When the names could not be made
// the class is told by its rendered name instead (said once), so a class that has a row gets it either way. Game
// thread.
const Family* FamilyOfClass(void* cls);

// The install's park of `actor`, the mirror of element `eid`, by its class's row (a class with none has both ticks
// parked): the movement tick, the actor tick unless the row keeps it, what the row arms, and the kerfur's timers.
// Game thread.
void ParkMirror(void* actor, coop::element::ElementId eid);

}  // namespace coop::npc_mirror_brain
