// ue_wrap/actors/arir_follower.h -- engine access for the following Ariral (npc_arirFollower_C) and the classes that
// run its graph. Engine-wrapper layer (principle 7): reflected reads and calls, and the graph's own questions asked as
// the graph asks them, with no gameplay, network or coop state. Game thread. Implementation:
// src/ue_wrap/actors/arir_follower.cpp.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::facts { class Function; }

namespace ue_wrap::arir_follower {

// The graph's loops by their EntryPoint. Each loop's wait comes back to its start after a delay.
inline constexpr int32_t kEntryRob       = 1309;   // looks for a player within reach, and robs or punches them
inline constexpr int32_t kEntryRobMeet   = 1608;   // the same pass from the player it has met on, its wait not asked for
inline constexpr int32_t kEntryRobWait   = 3653;
inline constexpr int32_t kEntryShove     = 6397;   // pushes what lies about it, a door included
inline constexpr int32_t kEntryShoveWait = 9826;
inline constexpr int32_t kEntryEyes      = 10044;  // takes a thing that lies before its eyes
inline constexpr int32_t kEntryEyesWait  = 10537;
inline constexpr int32_t kEntryRunAway   = 26779;  // `runAway`: it says it has slapped, walks off and is gone

// Is the actor hidden, or its mesh, or its mesh turned off; and the name of the material its mesh shows in the first slot.
bool IsHidden(void* follower);
std::wstring WornMaterial(void* follower);
// The graph itself and `pickup`, for a watch.
const ue_wrap::facts::Function& GraphRow();
const ue_wrap::facts::Function& PickupRow();

// Is it the following Ariral itself or the pig beater, and not the slapper, the third class that runs the graph?
bool IsFollowerOrPigBeater(void* actor);

// Does it run the graph: the following Ariral itself, the pig beater or the slapper?
bool RunsGraph(void* actor);

// `throwingProp`, the thing it carries (null for none), and `slapped`, set by its one punch. False when the class has
// no such property.
bool ReadThrowingProp(void* follower, void*& prop);
bool ReadSlapped(void* follower, bool& slapped);
// `stolenThing`, the thing a slapper was born for, which its `finished` puts back; null when none, gone, or the class
// has none.
void* StolenThing(void* slapper);

// The players within the rob pass's reach, in the order its own overlap answers them: the pass meets the first alone. At
// most `maxOut`; how many were copied to `out`.
int32_t PlayersWithinReach(void* follower, void** out, int32_t maxOut);
// Has the graph, about to run `kEntryRobMeet` in `locals` of `graph`, meet `player`. False when it keeps no such local.
bool MeetPlayer(void* graph, uint8_t* locals, void* player);
// Runs the graph from `entry`, as a loop's own wait does. False when the call did not run.
bool RunGraph(void* follower, int32_t entry);
// `specificTarget`, whom it was told to follow; null when nobody, and it follows player pawn 0.
void* SpecificTarget(void* follower);
// `subPawn`, the body that walks the route to player character 0 and says whether the follower can go there; null when
// none stands.
void* SubPawn(void* follower);
// Every live creature that runs the graph, copies among them; how many were copied to `out`.
int32_t ListAll(void** out, int32_t maxOut);

// The rob pass's own trace from the follower to `player`. False when something stands between them, or when the trace
// cannot be made.
bool SeesPlayer(void* follower, void* player);

// The actors the shove's own overlap answers, at most `maxOut`; how many were copied to `out`.
int32_t ThingsWithinShove(void* follower, void** out, int32_t maxOut);

// `pickup(prop, out taken)`, the graph's own take, and `pickupAnimm()`, which carries the thing to its hand. False when
// the call did not run.
bool Pickup(void* follower, void* prop, bool& taken);
bool PickupAnim(void* follower);

// `playerSwing()`, its answer to a swing of its player's, which it asks GetPlayerPawn(0) for: within 500 of that pawn it
// takes 2 off the Arirals' reputation. False when the call did not run.
bool HearSwing(void* follower);

// The montage BeginPlay starts on `throwHands`, started as BeginPlay starts it. False when a read or the call fails.
bool PlayHandsIdle(void* follower);

}  // namespace ue_wrap::arir_follower
