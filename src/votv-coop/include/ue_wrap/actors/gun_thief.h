// ue_wrap/actors/gun_thief.h -- engine access for npc_arirGunStealer_C, the Ariral that steals the Ariral gun. Engine-
// wrapper layer (principle 7): reflected reads and calls, and the graph's own questions asked as the graph asks them,
// with no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/gun_thief.cpp.

#pragma once

#include <cstdint>

namespace ue_wrap::facts { class Function; }

namespace ue_wrap::gun_thief {

// The graph's entries by their EntryPoint.
inline constexpr int32_t kEntryArrived    = 7189;  // the walk to the gun succeeded: its physics off, the pull starts
inline constexpr int32_t kEntryPulled     = 7221;  // the pull is over: the gun is on its hand, and it walks off
inline constexpr int32_t kEntryFailed     = 7226;  // the walk to the gun failed: it judges again after a delay
inline constexpr int32_t kEntryWander     = 196;   // after a delay it walks to a random point
inline constexpr int32_t kEntryWalk       = 540;   // its walk to `arirGun`, or to the first player where it has none
inline constexpr int32_t kEntryUnseen     = 434;   // neither was rendered for 3 s: destroys the gun, then itself
inline constexpr int32_t kEntryUnseenSelf = 525;   // destroys itself alone
inline constexpr int32_t kEntryAway       = 1156;  // the walk off is over: destroys the gun, then itself
inline constexpr int32_t kEntryAwaySelf   = 1247;  // destroys itself alone
inline constexpr int32_t kEntryStay       = 1402;  // copies one value and ends
inline constexpr int32_t kEntryFists      = 7131;  // the punching timer: players, props and doors its fists reach

// The key its graph looks the gun up by: getObjectFromKey, at offset 319 of its ubergraph.
inline constexpr const wchar_t* kGunKey = L"arirGun";

// The graph itself, for a watch.
const ue_wrap::facts::Function& GraphRow();

// Whether `actor` is the gun, prop_arirGun_C or a child of it.
bool IsGun(void* actor);

// `arirGun`, the gun it is after (null for none), and `slapped`, set by its one punch. False when the class has no such
// property.
bool ReadGun(void* thief, void*& gun);
bool WriteGun(void* thief, void* gun);
bool ReadSlapped(void* thief, bool& slapped);

// The actors its fists reach, as its punch sphere's own overlap answers them, in that order and at most `maxOut`; how
// many were copied to `out`.
int32_t WithinFists(void* thief, void** out, int32_t maxOut);

// The walk to the gun told as it ends: `Arrived` runs the delegate of its success, `GaveUp` that of its failure. False
// when the call did not run.
bool Arrived(void* thief);
bool GaveUp(void* thief);

// The delegate that ends its walk off: it destroys the gun and itself. For a drill.
bool End(void* thief);

}  // namespace ue_wrap::gun_thief
