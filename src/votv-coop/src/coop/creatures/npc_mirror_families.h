// coop/creatures/npc_mirror_families.h -- one row per creature family: what its mirror runs of its Blueprint, what is
// set up for it and what its install parks. Src-local, for the creature lanes; the rows are npc_mirror_families.cpp.
// Coop layer; game thread.

#pragma once

#include "coop/creatures/creature_show_table.h"  // AssetKind
#include "coop/element/element.h"                // ElementId
#include "ue_wrap/actors/creature_body.h"        // AttachRules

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
    // PropMesh is a static mesh component the property names: it crosses as a hash of the name of the list_props row
    // whose mesh it shows (ue_wrap/actors/prop_gather), 0 for nothing shown.
    // Aim is the relative turn of the component the property names, as the yaw step 0..89 plus 90 times the pitch step
    // 0..45, four degrees each. Fade is the timeline the property names: 1 while it heads to its end or stands there, 0
    // when it is reversed or never started; the copy plays or reverses its own. Pitch is the pitch multiplier of the
    // audio component the property names, in tenths, held inside min and max. Hue is the property's HSV vector in one
    // number (creature_look's HueValue); it takes every int32, so its min and max are INT32_MIN and INT32_MAX.
    // Held is the object the property holds, as its element id, 0 for none; the copy shows its mirror of that prop in the
    // hand (coop/creatures/kerfur_held). Player is the player whose body the property holds, as the slot, -1 for none; the
    // copy holds that player's body on this machine.
    enum class Kind : uint8_t {
        Bool, Int, ActorHidden, Float, Asset, ActorSolid, Timeline, PropMesh, Aim, Fade, Pitch, Hue, Held, Player
    };
    Where where;
    const wchar_t* property;  // unused for ActorHidden and ActorSolid
    Kind kind;
    int32_t min, max;         // a value outside is never written
    const wchar_t* after;     // a plain function of the class, called on the actor after the write; null for none
    // What an Asset look holds; a value of another kind is never read or written.
    coop::creature_show_table::AssetKind asset = coop::creature_show_table::AssetKind::None;
    // Called on the copy after a write that changed what it holds, for a step the value alone does not make; null for
    // none. An Asset look cannot be read back there, so it is called on each of its writes.
    void (*shown)(void* actor, int32_t value) = nullptr;
};

// The longest place a Timeline look carries, ms.
inline constexpr int32_t kTimelineMaxMs = 600000;

// The largest number an Aim look carries: 90 yaw steps by 46 pitch steps, less one.
inline constexpr int32_t kAimMax = 4139;

// Where a class's BeginPlay hangs its mesh: on the component its property `component` holds, by these rules.
struct MeshParent {
    const wchar_t* component = nullptr;  // null for a mesh that stays where its class put it
    ue_wrap::creature_body::AttachRules rules{};
};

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
    // Shows what the refused BeginPlay would have past the mesh's parent and `anim` (meshParent, animClass below),
    // false when a step did not run; null when there is nothing more to show.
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
    // The mesh's parent and the AnimBP kept in `anim`, both the class's BeginPlay's (ue_wrap/actors/creature_body);
    // no component and null for a class whose BeginPlay sets neither.
    MeshParent     meshParent{};
    const wchar_t* animClass = nullptr;
    // The class's graph turns its mesh apart from the actor, so the host streams the mesh's world yaw and the copy's
    // mesh takes it (kEntityPoseBitHasBodyYaw); an element of the class keeps this word from its bind.
    bool           meshTurns = false;
    // The class's sound with no place (PlaySound2D) is heard by everyone, so the host sends it. False elsewhere: in the
    // other parked classes that sound belongs to the one player touched (eyer's bite, krampus's stab, the slap of the
    // antibreather and the follower, a wisp's teleport and pain), and sent, every guest would hear another's hurt.
    bool           flatForAll = false;
    // Run on the mirror before the client destroys it, for what setUp or the copy's own play made that the refused
    // ReceiveDestroyed would have ended; null when there is nothing.
    void (*onEnd)(void* actor) = nullptr;
};

// What the refused BeginPlay would have shown, set up on the mirror `actor` by its family's row, in its order: the
// mesh's parent, the animation instance in `anim`, then the row's setUp. Every step runs; false when one did not.
// `adopted` is setUp's. Game thread.
bool Present(const Family& family, void* actor, bool adopted);

// Whether the row has anything for Present to set up.
inline bool HasPresentation(const Family& family) {
    return family.meshParent.component || family.animClass || family.setUp;
}

inline constexpr size_t kFamilyCount = 36;
extern const Family kFamilies[];  // kFamilyCount rows

// centipedeHead_C's entries that its copy's body hangs on, which the red arms of wolfgang_drill refuse.
inline constexpr int32_t kWolfgangBegin = 12586;  // ReceiveBeginPlay: births the body
inline constexpr int32_t kWolfgangEnd = 15741;    // ReceiveDestroyed: ends it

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

// Whether `cls`, by its row or else by the nearest parked row up its chain, turns its mesh apart from the actor. Asked
// once, at an element's bind. Game thread.
bool MeshTurns(void* cls);

// The row of exactly `cls`, parked or not (a subclass is no row's); null when none. When the names could not be made
// the class is told by its rendered name instead (said once), so a class that has a row gets it either way. Game
// thread.
const Family* FamilyOfClass(void* cls);

// The install's park of `actor`, the mirror of element `eid`, by its class's row, or else by the nearest parked row up
// its chain (a class with neither has both ticks parked): the movement tick, the actor tick unless the row keeps it,
// and what the row arms. Game thread.
void ParkMirror(void* actor, coop::element::ElementId eid);

}  // namespace coop::npc_mirror_brain
