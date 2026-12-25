// ue_wrap/core/trace.h -- standalone engine access for line-of-sight traces
// (UKismetSystemLibrary::LineTraceSingleForObjects). Principle-7 engine-wrapper
// layer: wraps the KSL CDO/UFunction resolve + the ParamFrame plumbing of a world
// line trace. NO network logic, NO gameplay state.
//
// One owner of the trace primitive: LineHitForObjects, over any object-type set and ignore list; LineHitChannel is the same
// line over one trace channel (the one the player's swing uses), and CapsuleDrop a capsule let down over one collision profile.
// The {WorldStatic, WorldDynamic} helpers below are that call with the native canReach's own set;
// wisp.cpp's canReach parity trace, nameplate occlusion, and the director's stuck line and slope
// detour use them.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::trace {

// Line trace start->end against the {WorldStatic, WorldDynamic} object set (the
// native canReach's own set: EObjectTypeQuery1/2 -- level geometry, doors, props;
// NOT pawns, so player bodies never self-block). bTraceComplex=false,
// bIgnoreSelf=true. `worldCtx` is any live actor (the WorldContextObject).
//
// Returns  1 = blocked (something static/dynamic between start and end),
//          0 = clear line,
//         -1 = unresolvable (KSL CDO/UFunction not ready, null ctx, call failed)
//              -- the caller picks its own safe default.
// Game thread only (dispatches a UFunction).
int LineBlockedStatDyn(void* worldCtx, const FVector& start, const FVector& end);

// What a trace hits first: the hit's actor, component and physical material (live, or null), and its
// impact point and normal, read from the call's FHitResult by the struct's reflected member
// offsets (ue_wrap/engine/hit_result). `blocked` false on a clear line.
struct Hit {
    bool    blocked = false;
    void*   actor = nullptr;
    void*   component = nullptr;
    void*   physMaterial = nullptr;
    FVector point{};
    FVector normal{};
    float   distance = 0.f;       // how far the traced shape went
    bool    startInside = false;  // it began inside what it hit
};

// The same trace as LineBlockedStatDyn, over the object types `objectTypes[0..nTypes)` (EObjectTypeQuery
// values, one byte each: 0 WorldStatic, 1 WorldDynamic, 2 Pawn, 3 PhysicsBody) and ignoring the actors
// `ignore[0..nIgnore)` (null when nIgnore is 0). The arrays are only read, for the length of the call.
// bTraceComplex=false, bIgnoreSelf=true: `worldCtx`'s own actor is ignored too. False when
// unresolvable (as -1 above), on a null `out`, or when FHitResult's layout does not resolve: a
// hit that cannot be read is "could not trace", never a clear line.
// Game thread only.
bool LineHitForObjects(void* worldCtx, const FVector& start, const FVector& end, const uint8_t* objectTypes,
                       int32_t nTypes, void* const* ignore, int32_t nIgnore, Hit* out);

// A body let straight down: a capsule of `radius` and `halfCm` swept from `centre` by `downCm`, stopped by what blocks the
// "Pawn" collision profile (KismetSystemLibrary::CapsuleTraceSingleByProfile), so by what holds a player up or stands in
// one's way. By profile and not by object type: a trigger volume overlaps a player and does not hold one, and an
// object-type trace meets it. A mesh asked by its triangles answers at its surface only: a hollow wider than the capsule
// is free. As LineHitChannel otherwise. Game thread only.
bool CapsuleDrop(void* worldCtx, const FVector& centre, float radius, float halfCm, float downCm, void* const* ignore,
                 int32_t nIgnore, Hit* out);

// The line trace of one TRACE channel, not of object types: KismetSystemLibrary::LineTraceSingle, the call the player's own
// swing makes (mainPlayer_C::attack, channel 0 = TraceTypeQuery1, the Visibility channel), so the first blocking hit is the one
// the swing would strike. `ignore[0..nIgnore)` are skipped and `worldCtx`'s own actor too (bIgnoreSelf). bTraceComplex=false.
// False when unresolvable, on a null `out`, or when FHitResult's layout does not resolve (as LineHitForObjects); `out->blocked`
// false on a clear line. Game thread only.
bool LineHitChannel(void* worldCtx, const FVector& start, const FVector& end, uint8_t channel, void* const* ignore,
                    int32_t nIgnore, Hit* out);

// The same line swept by a sphere of `radius` cm (KismetSystemLibrary::SphereTraceSingle), as the player's own look is. False for
// a radius that is not above 0, and as LineHitChannel otherwise. Game thread only.
bool SphereHitChannel(void* worldCtx, const FVector& start, const FVector& end, float radius, uint8_t channel,
                      void* const* ignore, int32_t nIgnore, Hit* out);

// The object-type trace swept by a sphere of `radius` cm (KismetSystemLibrary::SphereTraceSingleForObjects), the shape the
// disintegrator's own shoot uses. False for a radius that is not above 0, and as LineHitForObjects otherwise. Game thread only.
bool SphereHitForObjects(void* worldCtx, const FVector& start, const FVector& end, float radius, const uint8_t* objectTypes,
                         int32_t nTypes, void* const* ignore, int32_t nIgnore, Hit* out);

// What the {WorldStatic, WorldDynamic} trace hits first (a pawn and a physics body are not in the set).
// False when unresolvable (as -1 above); `out->blocked` false on a clear line. Game thread only.
bool LineHitStatDyn(void* worldCtx, const FVector& start, const FVector& end, Hit* out);

// The actors whose components overlap the sphere (`center`, `radius`) over the object types `objectTypes[0..nTypes)`, as the
// engine's own KismetSystemLibrary::SphereOverlapActors answers (one call for the whole ball), skipping `ignore[0..nIgnore)`.
// At most `maxOut` are copied to `out`; `*count` is how many were copied and the engine's own answer buffer is released.
// False when unresolvable. Game thread only.
bool SphereOverlapActors(void* worldCtx, const FVector& center, float radius, const uint8_t* objectTypes, int32_t nTypes,
                         void* const* ignore, int32_t nIgnore, void** out, int32_t maxOut, int32_t* count);

// The same over an axis-aligned box of `halfExtent` around `center` (KismetSystemLibrary::BoxOverlapActors). Game thread.
bool BoxOverlapActors(void* worldCtx, const FVector& center, const FVector& halfExtent, const uint8_t* objectTypes,
                      int32_t nTypes, void* const* ignore, int32_t nIgnore, void** out, int32_t maxOut, int32_t* count);

}  // namespace ue_wrap::trace
