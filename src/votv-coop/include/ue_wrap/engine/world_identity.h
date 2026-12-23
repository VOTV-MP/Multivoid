// ue_wrap/engine/world_identity.h -- which UWorld is current, and which UWorld a given
// UObject belongs to. After a world transition the dying world's actors are not kill-flagged
// until the eventual GC purge, so every liveness-based predicate keeps answering alive for
// them: a solo quit-to-menu left the dead pawn resolvable for the better part of a minute, and
// a widget scan fed that dead world's controller into every live widget, thousands of
// absorbed access violations per second. World gates must key on world identity or
// travel-start signals, never on per-object liveness; this module is that key. Everything
// here is a comparison token: the returned pointers are identities, not objects, and are
// never dereferenced, since a dead world's address is exactly the value this module exists
// to recognise. The engine wrapper's world context cannot serve: it resolves to the immortal
// GameInstance by design and is constant across every travel. A departed world can also stay
// in the object array indefinitely: after a coop session one was left kill-flagged with a
// null level and never purged, since our own rooted proxy mirrors anchored it through their
// Outer chain (their un-root ran only for a live actor, and at a world teardown every mirror
// reports not alive); a pin is now owned by a GcPin and released from its destructor.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::world_identity {

// The UWorld the game is running right now, as an opaque identity, or null if it cannot be
// determined (boot, mid-travel, or an unresolved reflection lookup after a recook; see
// Degraded). Resolved from the immortal chain GameInstance, first local player, player
// controller, outer chain, the level's owning world. Memoised on the game thread at a fixed
// cadence and published to an atomic, so calls from any other thread are a single relaxed
// load and never touch engine memory.
void* CurrentWorld();

// The UWorld `obj` belongs to, or null when `obj` is not world-scoped (a class, a UFunction, a
// class-default object, a cooked asset, the GameInstance); those legitimately outlive worlds,
// and a null answer means no world term, not a failed lookup. Walks the Outer chain (bounded)
// for a level and reads its owning world; a world met directly in the chain answers for
// itself. `obj` must be slot-validated by the caller in the same game-thread task, since this
// dereferences it.
void* WorldOf(void* obj);

// Which of the game's worlds is current, the question every world gate actually asks,
// answered by the one reader a dying world cannot hold alive. Computed inside the refresh, at
// the instant the pointer comes out of the engine's own field, because the identity above
// must never be dereferenced by a consumer. Unknown is a third value on purpose and never
// means left: CurrentWorld is legitimately null across a travel (about a second for the boot
// travel and the quit-to-menu), and a gate that read null as no-longer-in-gameplay would act
// on a peer in the middle of a level load. Every consumer decides what Unknown means for it:
// a gate that starts something wants a positive Gameplay, a gate that ends something wants a
// positive Other, and neither may fire on Unknown.
//
// A world is what its own game mode says, never its name: a mainGamemode_C past its begin play, not the menu, that began
// with a save (`editor` false; the preload world and the menu have it set). Any map name, a sandbox map included.
enum class WorldKind : uint8_t {
    Unknown = 0,  // not determinable this instant: boot, mid-travel, a game mode that has not begun play, or Degraded()
    Gameplay,     // a world whose game mode is mainGamemode_C, is not the menu and began with a save -- every mode and map
    Other,        // a world whose game mode is not mainGamemode_C, or whose mainGamemode_C is the menu or began with no save
};
WorldKind CurrentWorldKind();

// The kind of the world `obj` belongs to by its outer chain, not the current world's refreshed answer: a watch inside a
// level load asks it of the object being loaded. Unknown when `obj` is not world-scoped, its world is not live or its game
// mode has not decided. `obj` must be live at the call. Game thread.
WorldKind KindOfWorldOf(void* obj);

// The name of the world the game is running, as the engine names the map's world ("Untitled_1", "flatgrass"), read at the
// call and not kept; empty when no live world can be determined. Compare it ignoring case, as the engine does: the game asks
// for "untitled_1". For a dev judge that asks which map came up. Game thread.
std::wstring CurrentWorldName();

// The local player's controller off the same chain, read at the call and not kept; null while the chain cannot be read. A
// read of the engine's own fields, no call into the engine, so it is cheap enough for a tick. Game thread.
void* LocalController();

// Bumped every time CurrentWorld is observed to change: a cheap staleness token for callers
// that would rather compare one integer than two pointers. Starts at 1, so a zero-initialised
// stamp is always stale.
uint32_t Generation();

// A function told, on the game thread, each time CurrentWorld is observed to change: it runs inside the refresh, in the
// task that bumped Generation, after the bump and before any caller reads the new world. For a holder of something
// that belongs to one world and must forget it at once, where Generation is a poll. It runs with the refresh's
// re-entrancy brake held, so it may call into the engine but must not wait on the world being resolved. A plain
// function, not a closure, and it must not throw (noexcept: a throw would skip the other listeners of this edge, whose
// refresh clock has already moved on); any number, none removed. Registering one twice is one entry. False only for a null function. Game thread.
using WorldChangeFn = void (*)() noexcept;
bool AddWorldChangeListener(WorldChangeFn fn);

// A function told, on the game thread, once per world: the first refresh that reads this world's kind as Gameplay (a game mode
// that has begun play, is not the menu and began with a save), after the generation bump that named the world. It never fires
// for a world that reads Unknown or Other, and not twice for one world however the kind flickers after. It runs inside the
// refresh under the same brake and rules as the world-change listeners: a plain function, noexcept, any number, none removed,
// one entry when registered twice. False only for a null function. Game thread.
using GameplayFn = void (*)() noexcept;
bool AddGameplayListener(GameplayFn fn);

// A function told, on the game thread, once per world: the first refresh that reads this world's kind as Other (the menu, a
// world that began with no save, a game mode that is not the game's own), after the generation bump that named the world. A
// world that reads Unknown (a travel, a game mode that has not begun play) tells nothing, so this is the positive "this world
// is not a gameplay world" that a gate ending something waits for. Same rules as AddGameplayListener. False only for a null
// function. Game thread.
using OtherFn = void (*)() noexcept;
bool AddOtherListener(OtherFn fn);

// True when the reflection lookups this module needs could not be resolved (a recook renamed
// the owning-world, player-controller or local-players property, or either of the two classes
// the chain needs, or the game's game mode class is listed while the four classes of the chain are not all ready: a class
// that is never listed once the world is up ends here, with no clock). In that state CurrentWorld returns null, and every world term that guards
// a cached object read must fail open: degrading to the liveness-only behaviour is a
// performance defect, while failing closed would make every cached actor read as dead and
// take the whole mod down. The exception: a gate that decides whether to act on the world,
// rather than whether a pointer is still valid, fails closed here on purpose, because Unknown
// is not a licence to act; the registry reaper neither reaps nor flees on Unknown, accepts
// that a genuine recook stops its safety net, and says so in a one-shot alarm keyed on a
// sustained Unknown rather than on this flag.
bool Degraded();

// The one-shot error log and the degraded latch, called internally; exposed so the boot health
// check can report the same fact in the same place every other version-surface break is
// reported.
void LogResolutionStateOnce();

// [dev] VOTVCOOP_WORLD_ID_PROBE=1: a 1 Hz comparison dump of the candidate current-world
// readers (this module's chain, the lookup by class, the live-world census) alongside the
// world of whatever the caller believes is the local pawn; the instrument that measures
// whether the chain actually moves at a solo quit-to-menu. The pawn is passed in rather than
// resolved here, since this module is engine substrate and must not reach up into the player
// registry. Pass null with no candidate. Game thread only; a no-op when unset.
void TickProbe(void* localPawnForCompare);

}  // namespace ue_wrap::world_identity
