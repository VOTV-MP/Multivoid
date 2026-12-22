// coop/dev/atv_spawn_near.h -- what the ATV drills share to put an ATV of their own into the world: the host spawns an ATV_C
// at a NavMesh point near a place it names, or at one clear of every player around a base ATV, and reads the key the lane's
// table holds it under once that key can ride a lobby-chat line. The ATV health drill's `spawned` arm, the hostile drill's
// `atv_` family, the ATV drill's joiner step and the seat drill all place their ATVs through it. Private to coop/dev. Dev
// only; game thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <string>

namespace coop::dev::atv_spawn_near {

inline constexpr float kProjectCm = 300.f;   // the NavMesh query's box about the point, on all three axes
inline constexpr float kLiftCm = 50.f;       // the ATV is born this far above the NavMesh point

// One spawn: the actor, and on a failure the three words a drill's FAIL line carries.
struct Spawned {
    void*            actor = nullptr;
    ue_wrap::FVector onMesh{};                // the NavMesh point the ATV was lifted from
    const char*      what = nullptr;          // null on success
    const char*      want = nullptr;
    char             got[96] = {};
    bool             noNav = false;           // the failure was only that no NavMesh point lies near `point`
};

// Spawns an ATV_C kLiftCm above the NavMesh point nearest `point`. `world` is any live actor of this world. False, with
// the failure words and `noNav` set, when the class is not loaded, no NavMesh point lies within kProjectCm of `point`,
// or the spawn returned nothing.
bool SpawnAtNav(void* world, const ue_wrap::FVector& point, Spawned& out);

// A second ATV born on the NavMesh at a bearing and distance from the ATV under `baseKey` that no player stands near (700 cm
// from the local player and every puppet this peer holds): eight bearings at 2000, 1500, 1000 and 700 cm, the farthest ring
// first. `next` is the index of the first candidate tried (0 = the first), left one past the candidate that spawned, so a
// caller that rejects a spawn asks again from `next` and is offered the next place. False, with `why`, when the base ATV or
// the local player does not read, a spawn failed, or no candidate from `next` on is left.
bool SpawnApart(const std::wstring& baseKey, ue_wrap::CachedObjRef& out, std::string& why, int& next);

// An ATV born facing a straight it can drive: `laneCm` of ground that is NavMesh all the way, rises or falls under
// kLaneStepZCm every kLaneStepCm, and has room for the ATV's width. Seven rings about the ATV under `baseKey`, eight bearings
// each, clear of the players as SpawnApart's; at each place sixteen headings; the first place a route from the base ATV reaches
// is taken. The spawned actor's forward vector is the heading. False, with `why`, when the base ATV or the local player does
// not read, the spawn failed, or no place has such a straight (`why` says the longest one found).
inline constexpr float kLaneStepCm = 200.f;
inline constexpr float kLaneStepZCm = 35.f;   // ten degrees
bool SpawnFacingLane(const std::wstring& baseKey, float laneCm, ue_wrap::CachedObjRef& out, std::string& why);

// The same search about the ATV under `key`, which is then put there itself, still, with that straight behind it: its riders stay
// on it. For a leg on the reverse key. Game thread.
bool PutBackingLane(const std::wstring& key, float laneCm, std::string& why);

// The lane's table row for `atv` under a key a chat line can carry: Ok with the key, Wait while the table does not hold it
// yet, Bad with `*why` when the key holds a space or a non-ASCII character.
enum class Key : unsigned char { Wait, Ok, Bad };
Key KeyOf(void* atv, std::wstring* key, const char** why);

}  // namespace coop::dev::atv_spawn_near
