// coop/dev/births_drill_internal.h -- what the creature births drill's halves share. See coop/dev/births_drill.h. The
// turns are drill_turns.h's, under the tag and signal stem `births`.

#pragma once

#include "drill_turns.h"  // the two-peer turns (src-local)

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace coop::dev::births_drill::detail {

namespace TU = coop::dev::drill_turns;

// The classes the steps bear; the number goes into commands and into the marker's token. From Fireball on they are no
// creatures: listed world actors, and from TvFloor on props.
enum class Kind : uint32_t {
    Kerfur, Follower, Deer, Krampus, Slither, Antibreather, PigBeater, Shooter, Hound, Slapper, Zombie, Fireball, Wendussy,
    Fire, TvFloor, TvFloor1, Count
};
const wchar_t* ClassName(Kind kind);

// ---- the world (game thread) ----

bool Load(Kind kind);  // the class is loaded here

// The live instances of a kind's exact class at one moment.
struct Seen {
    std::vector<std::pair<void*, int32_t>> live;
};
Seen Live(Kind kind);
std::vector<void*> NewSince(Kind kind, const Seen& before);
uint32_t Alive(Kind kind);
uint32_t Bound(Kind kind);     // the live ones that carry an element
bool HasElement(void* actor);

void* Me();
bool At(void* actor, ue_wrap::FVector& out);
// The point `dist` cm from `from` at `degrees`, on the NavMesh where one is near.
bool Beside(const ue_wrap::FVector& from, float dist, float degrees, ue_wrap::FVector& out);
bool Near(float dist, float degrees, ue_wrap::FVector& out);  // beside this player, at the first of 8 bearings with ground
void* Instance(const wchar_t* className);                            // a live one of the world, or null
void* Stand(const wchar_t* className, const ue_wrap::FVector& at);   // a new actor that is no creature, or null

// The reflected bodies a step raises; false when one does not resolve or the call fails.
bool SpawnKrampus(void* tree);
bool RunFollowerTrigger(void* trigger);
bool HitEgg(void* egg, void* player);
bool TryPigShooter(void* treehouse);
bool TickHound(void* ticker);
bool SpawnSlithers(void* spawner);
bool ThrowFireball(void* krampus);
bool BreakBottle(void* bottle);  // a bomb bottle's own break, which lights its fires

// A world actor's mirror made on this machine, counted by class for the steps that judge one by its making.
void NoteMade(const wchar_t* className);
uint32_t Made(Kind kind);

uint32_t GrayboarsNear(void* treehouse);  // the grayboars within its 100 m reach
bool SlapperFree();                       // the gamemode counts no slapper and no boar invasion runs
bool IsNight();                           // day 8 or later, 20:00 to 06:00

// A pillow of the slapper summoner stood beside this player and moved 110 m away from `other`.
bool StandThief(const ue_wrap::FVector& other);

uint64_t HintRefusals();  // refusal lines this process's hint feed has taken

// ---- the halves ----

void RunGuest();
void RunHost(const std::string& list);

}  // namespace coop::dev::births_drill::detail
