// ue_wrap/actors/prop.h -- Aprop_C accessors. VOTV's physics-grabbable props share the base class
// Aprop_C (about 540 derivatives), and the fields live at fixed offsets in the base: propData
// (with `heavy` inside it), Static, frozen, Key and StaticMesh. sdk_profile.h holds every one
// of those offsets. The cross-peer identifier is the Key FName's ToString'd value, the save
// UUID, never the ComparisonIndex. The readers are plain memory reads with no liveness
// checks: the caller owns liveness.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ue_wrap/core/class_resolve.h"  // Family, Load (the trash verdict resolves a class name)
#include "ue_wrap/engine/engine.h"      // FVector
#include "ue_wrap/core/reflection.h"  // FName
#include "ue_wrap/actors/prop_flags.h"  // the physics-state flags and their verbs
#include "ue_wrap/actors/prop_events.h"  // the base class's grab prelude and throw

namespace ue_wrap::prop {

// True if `obj`'s class derives from prop_C (a SuperStruct walk, at most 16 hops); false for null.
// Safe in a hot loop over the GUObjectArray.
bool IsDescendantOfProp(void* obj);

// The same check on a UClass directly (a UFunction's Outer, say); not a metaclass check. False
// for null.
bool IsClassDescendantOfProp(void* cls);

// The descent test the two above are built on: does `cls` reach `base` within 16 hops. Both are
// UClass pointers; false for either null.
bool WalksToBase(void* cls, void* base);

// The Is* tests below: a missing class (the prop base or a trash base) is resolved on the game
// thread (unless provably off it; before its id is known every thread passes); another thread (a
// ProcessEvent observer on an animation worker) is answered from the published pointers, and
// the first ask of an unresolved class there is logged once.
// True if `obj`'s class is a prop-shaped interactable lineage: Aprop_C, or one of the trash
// families with the same BP interaction protocol (GetKey, canBeUsedHold, playerTryToHold):
// AactorChipPile_C, Aprop_garbageClump_C, AtrashBitsPile_C and their _erie, _leaves and
// _wetConcrete subclasses. The gate for grab, Init and destroy observers where the coop layer
// means any keyed interactable; an Aprop_C-only gate let chipPile and clump through unsynced.
// Class pointers cached at first call; false for null.
bool IsKeyedInteractable(void* obj);
bool IsClassKeyedInteractable(void* cls);

// The family a resolver caller names for a keyed interactable: a class class_resolve loads on a wire name is
// accepted only when IsClassKeyedInteractable holds for it.
const class_resolve::Family& PropFamily();

// True only for actorChipPile_C or a subclass, the grabbable pile (not the clump, not
// trashBitsPile). False for null.
bool IsChipPile(void* obj);

// True only for prop_garbageClump_C or a subclass (the variants and prop_dirtball_C), the carried
// ball a chipPile morphs into on grab. A pointer-chain test, no strings. False for null.
bool IsGarbageClump(void* obj);

// A chip pile or a garbage clump: the two forms one trash entity rests in. A pile is the common
// one; a clump at rest is a pile that could not turn back (its re-pile refuses a hit on a simulating
// body, a slope, a holder whose hand is busy), and the game saves and loads it as a clump. False
// for null.
bool IsTrashActor(void* obj);

// The same two tests taken on a CLASS NAME rather than an instance, for a wire payload that
// names its class before any actor exists: true for the chip-pile and garbage-clump families, a
// descendant test against the two bases rather than a string match, memoised per name so a spawn
// burst resolves each distinct class once. An unmemoised name resolves through class_resolve::ResolveClass
// under `load`: a host judging a CLIENT's class passes LookupOnly (a distinct unknown name costs an index
// lookup, never a load); anything else loads a class this peer has not loaded, so an unloaded trash class
// is not judged a plain prop. A class that is not Found answers false and is not memoised, nor is a verdict
// taken while one of the two bases is still unresolved. Game thread.
bool IsTrashClassName(const std::wstring& className, class_resolve::Load load);
bool IsClumpClassName(const std::wstring& className, class_resolve::Load load);

// The two trash base UClasses themselves, from the same cache the tests above use; null until
// the class is loaded. A caller that needs the class rather than the test -- a hook resolving a
// verb declared on the base, a spawn of the mirror form -- takes it here instead of spelling the
// asset name a fourth time. Game thread.
void* ChipPileClass();
void* GarbageClumpClass();
// The dispenser pile's class, from the same cache, for a consumer that resolves a verb declared
// on it rather than testing an instance. Null until the class is loaded. Game thread.
void* TrashBitsPileClass();

// The AtrashBitsPile_C test and its collect counters, amountA and amountB
// (raw int32); the displayed count is their sum, formatted live by lookAt, so raw writes are
// consistent (no refresh verb exists). The pair returns false for any other actor.
bool IsTrashBitsPile(void* obj);
// A readiness probe for the scan hub: attempts the extra-base resolve once and says whether
// trashBitsPile_C is known, so the hub benches that consumer instead of letting IsTrashBitsPile
// re-ask per memo-missed class per pass. A resolved class is stored for good; a class that is not
// loaded costs one class-index lookup on every call.
bool EnsureTrashBitsPileResolved();

// True once the Aprop base class resolves; IsKeyedInteractable is vacuously false before that,
// and the re-seed consumer sits the pass out.
bool EnsurePropBaseResolved();
bool ReadTrashPileAmounts(void* actor, int32_t& a, int32_t& b);
bool WriteTrashPileAmounts(void* actor, int32_t a, int32_t b);

// The per-class Key reader for keyed interactables: an Aprop_C reads its own Key FName, a
// trashBitsPile or a building piece the Aactor_save_C one, and a chipPile or clump has no native
// field and answers only through the BP GetKey UFunction, resolved and cached per class and
// dispatched through ProcessEvent. NAME_None on failure. Game thread for the dispatch branch.
reflection::FName GetInteractableKey(void* obj);
std::wstring GetInteractableKeyString(void* obj);

// The Aactor_save_C::key field for any descendant of that class, and only for one. The
// reader above returns {0,0} for every class outside its lineages (the building pieces below are the one
// actor_save lineage it reads), which ToString renders "None", byte-identical to a keyless actor;
// Acremator_C and Adish_C derive from Aactor_save_C and carry a key that reader reports as None, so this
// one serves them. Class-gated, since AtriggerBase_C derives from AActor and keeps its key at another
// offset. "" when `obj` is not an actor_save descendant; a field read, any thread.
std::wstring GetActorSaveKeyString(void* obj);

// The same field with no class gate: for a caller that knows `obj` descends from actor_save_C. One memory read, with
// no engine call or resolve, so it is safe inside the engine's end of play. NAME_None for null.
reflection::FName ReadActorSaveKey(void* obj);

// The building pieces: nail_C, customWall_C, customWall_unfinished_C and poster_C with their subclasses, the
// actor_save_C children a player builds or hangs. Each of the four roots is a class_ready group made on the game thread
// at the first ask, published to an atomic when its class is listed and withdrawn when it is unlisted; another thread is
// answered from what is published. A piece is not a keyed interactable: no family test above accepts it. GetInteractableKey
// reads its actor_save key. False for null.
bool IsClassBuildPiece(void* cls);

// A counter that moves each time one of the four roots is published (first resolved, or again after the class index
// unlisted a class). A class asked before its root was published may read "not a piece" only for that reason, so a
// memo of the answer is dropped when this moves. Any thread.
uint64_t PieceRootsEpoch();

// [dev] false makes GetInteractableKey answer None for a building piece again (the building identity drill's red).
// On by default; any thread.
void SetBuildPieceKeyRead(bool on);

// Where a class keeps its key FIELD: prop_C's lineage its own `key`, trashBitsPile_C's lineage
// actor_save_C's. None for every other class, the chip pile and the garbage clump included: they have
// no key field and answer only through their blueprint getKey. Class-pure, so a caller may memoise
// it per class pointer. The trash base resolves through the object index, one lookup whether or not
// it is loaded. The building pieces are keyed (GetInteractableKey reads them) but this answers None for them:
// the key index asks the lanes registered with it (prop_key_index::RegisterLane) for the classes this does not
// own. Game thread.
enum class KeyField : uint8_t { None, Prop, ActorSave };
KeyField KeyFieldOf(void* cls);

// The key in that field, {0,0} (None) for KeyField::None. A field read that never dispatches, so a
// script-gate callback on getKey may call it. The caller has established that `obj` is live and of a
// class with that field.
reflection::FName ReadKeyField(void* obj, KeyField where);

// Aprop_C.Key; {0,0} for null. The caller has established a live Aprop_C.
reflection::FName GetKey(void* prop);

// The key as a string, the cross-peer-stable prop id: the same save UUID on both peers, whatever
// the per-process ComparisonIndex. Empty for null.
std::wstring GetKeyString(void* prop);

// The Aprop_C visual identity, the FName Name: the list_props row init() resolves
// the mesh, mass and collision from (the CDO's row is the cube; loadData restores it before
// re-running init). Empty for null or a non-Aprop_C. Crosses the wire so a mirror constructs as
// the real prop. Game thread (an FName pool read).
std::wstring GetPropNameString(void* prop);

// The same row, as the FName the field actually holds: no render, no allocation. The form to use
// in a walk over the object array, where the string form costs a render and a std::wstring per
// prop in the world. Zero ComparisonIndex for null, a non-prop, or an unset row.
reflection::FName GetPropName(void* prop);

// The Name row alone, written before FinishSpawningActor on a deferred-spawned Aprop_C, whose init pass then resolves it
// (a hand-item mirror's stamp). False for null, NAME_None or a non-Aprop_C. Game thread.
bool WritePropName(void* prop, reflection::FName nameRow);

// The pre-Finish identity write on a deferred-spawned Aprop_C mirror: Name (skipped
// for NAME_None) and the Static, removeWOrespawn, frozen and sleep bools before
// FinishSpawningActor, whose init pass then resolves list_props[Name] into the true mesh, mass,
// collision and SimulatePhysics, the field set and order the game's own loadData restore
// achieves, without the cube flash. False for null or a non-Aprop_C. Game thread.
bool WriteSpParityIdentity(void* prop, reflection::FName nameRow,
                           bool isStatic, bool removeWOrespawn,
                           bool frozen, bool sleep);

// Aprop_C.StaticMesh, the UPrimitiveComponent the physics handle or constraint binds.
void* GetStaticMesh(void* prop);

// The name of the mesh asset that component shows: what init() resolved from list_props[Name],
// or `00000000error`, the red ERROR init() falls back to when the row has no mesh. Empty for a
// non-Aprop_C or an unresolvable component. Game thread.
std::wstring GetShownMeshName(void* prop);

// The chipType variant selector of the pile and clump family (a 1-byte enum, 14 variants), which
// picks the mesh through Ulib_getFunc_C::getChipPileType. It lives at the same offset (0x0238)
// that is StaticMesh on an Aprop_C, so the offset resolves by reflection: -1 on a class without
// the property, where GetChipType returns 0 and SetChipType is a no-op, so both are safe on any
// actor. Per-class offset and setTex cached.
uint8_t GetChipType(void* actor);
// Writes chipType and dispatches the class's setTex, if any, to repaint; a no-op without the
// property. Game thread.
void SetChipType(void* actor, uint8_t chipType);

// A chipPile's chipType with the appearance rebuilt the game's own way: the write, then the
// pile's init(), which sets both the StaticMesh and the Collision component meshes from
// getChipPileType, as loadData does. A fresh SpawnActor runs init with the default chipType 0,
// so a runtime pile mirror needs this; a single SetStaticMesh cannot do it (two mesh
// components). A clump's setTex already repaints and it has no init. No-op elsewhere. Game
// thread.
void SetChipTypeAndRebuild(void* actor, uint8_t chipType);

// FindNearest's result.
struct NearestResult {
    void* prop = nullptr;
    void* mesh = nullptr;
    float dist = 0.f;
    std::wstring className;
    std::wstring keyString;
    bool heavy = false;
    bool isStatic = false;
    bool isFrozen = false;
};

// FindNearest's scan counts.
struct ScanStats {
    int totalScanned = 0;     // GUObjectArray entries walked
    int candidates = 0;       // Aprop_C-derived live actors seen
    int totalHeavy = 0;       // candidates with propData.heavy=1
};

// Actors the caller knows carry no independent identity, and so must never be the answer even
// when they are the right class in the right place. The scan makes its own structural exclusions
// -- a class default object, a child-actor component's child -- but a display actor another
// system owns and destroys on its own schedule is not visible from here: only the system that
// spawned it knows. Empty means the caller has nothing to exclude, never that it forgot to ask.
struct NearbyExclusion {
    void* const* actors = nullptr;
    size_t       count  = 0;

    bool Holds(void* a) const {
        for (size_t i = 0; i < count; ++i)
            if (actors[i] == a) return true;
        return false;
    }
};

// The nearest Aprop_C derivative to `anchor`, or the nearest heavy one, by a GUObjectArray walk;
// CDOs skipped, an unreadable position skipped. The cost is a ProcessEvent dispatch per
// candidate (about 2,000 in a populated scene) through our own detour, so never per frame or
// inside an observer; the autotest calls it once per grab routine.
//
// `lineage`, when given, keeps only the derivatives of that class -- the food family is a lineage
// and not a name prefix, so a caller that wants a food asks for prop_food_C and gets all 154 of
// them. A class that is not loaded answers nothing, which is the truthful answer: nothing of it
// exists in this world. `excluded` drops candidates the caller has already tried and rejected, so
// a second call walks past them instead of returning the same one.
NearestResult FindNearest(const FVector& anchor, bool wantHeavy = false,
                          ScanStats* outStats = nullptr,
                          const wchar_t* lineage = nullptr,
                          const NearbyExclusion& excluded = {});

// The body's velocity at this instant, through UPrimitiveComponent UFunctions on the StaticMesh;
// the host's release edge captures the inherited tracking velocity, the launch energy of a
// flick. Linear in cm/s, angular in deg/s; ok is false when the prop, mesh or UFunctions do not
// resolve. Two dispatches per call after the one-shot resolve; one with `linearOnly`, which leaves
// angularDegS zero for a caller that never reads it. Game thread.
struct VelocityState {
    FVector linearCmS{0.f, 0.f, 0.f};
    FVector angularDegS{0.f, 0.f, 0.f};
    bool ok = false;
};
VelocityState GetPhysicsVelocity(void* prop, bool linearOnly = false);

// One actor the nearby-same-class scan accepted: right class, right list_props row, inside the
// radius. `objIndex` is its GUObjectArray slot, which is the order the scan walks in.
struct NearbyCandidate {
    void*   actor    = nullptr;
    int32_t objIndex = -1;
    float   distCm   = 0.f;
};

// Everything the scan saw, filled only for a caller that asks. `candidates[0]` is what the scan
// returns, so a trace records the choice without changing it.
struct NearbyTrace {
    std::vector<NearbyCandidate> candidates;        // accepted, in slot order
    int32_t classMatches       = 0;                 // live, non-CDO actors of the class, any distance
    int32_t rowNameRejects     = 0;                 // ... rejected because the list_props row differed
    int32_t unreadRejects      = 0;                 // ... skipped because its location could not be read
    int32_t excludedRejects    = 0;                 // ... otherwise acceptable, but named by the caller
    float   nearestOutsideCm   = -1.f;              // nearest row-matching actor outside the radius, -1 if none
};

// The fuzzy dedupe for divergent-key spawns: the per-peer natural spawners (mushrooms,
// underground garbage) place the same logical entity with a different Key at a slightly different
// position, so the exact-key resolve fails and a duplicate follows. The instance in the lowest slot
// of the one loaded class named `className` (object_index::ClassByName, compared without case)
// within `radiusCm` of `anchor`, or null; null too when that class is not a prop's. Exactly that
// class, not its subclasses. `expectedPropName`, when non-empty, must also match the list_props row
// (cube and cubicleP_1 are both class prop_C; merging them rekeys the wrong object). Reads the
// object index as it stands, so a caller wanting the births up to now catches it up first. Its
// cost is that class's instances, never the object array. Passing `outTrace` checks every instance
// instead of stopping at the first accepted, and returns the same actor.
void* FindNearbySameClass(const std::wstring& className,
                          const FVector& anchor,
                          float radiusCm,
                          const std::wstring& expectedPropName,
                          const NearbyExclusion& excluded,
                          NearbyTrace* outTrace = nullptr);

// The nearest chipPile-family actor within `radiusCm`, or null; these are not Aprop_C, so the
// Aprop finders cannot see them. Trash piles load independently on each peer with key None, so
// position is their only cross-peer identity. `outDist` gets the distance, -1 on no match. One
// array walk; for grab events only.
void* FindNearestChipPile(const FVector& anchor, float radiusCm, float* outDist = nullptr);

// Restores the StaticMesh to QueryAndPhysics collision, the default for a movable prop. A
// natural spawner's spawnedNaturally disables collision until the BP graph restores it, and the
// convergence path (an exact or fuzzy match reusing the local actor) hijacks the actor before
// that completes; the fresh-spawn path runs init in FinishSpawningActor and needs nothing.
// False if the mesh or the UFunction does not resolve. Idempotent.
bool ForceRestoreDefaultCollision(void* prop);

}  // namespace ue_wrap::prop
