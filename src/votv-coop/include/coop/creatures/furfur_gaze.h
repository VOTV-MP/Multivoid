// coop/creatures/furfur_gaze.h -- whose eyes a Furfur answers to: the haunted player's view of it, which the host's
// graph reads as "rendered", and the Furfur's own eyes, which look at that player on every screen.
//
// The graph (wendussy_C) calls AActor::WasRecentlyRendered four times in its ubergraph, and the host's answers the
// first and the last of them for a showing that haunts a guest: `sens` (0.2) by the guest's aim being within 60 degrees
// of the Furfur at any moment of the last 0.5 s, both ways, and `disappear` (0.1) always false, so the host bears no
// dreamer for a guest's Furfur. The two of the event flag, and every other caller of the native, are not touched. The
// post hook is armed only while a showing is watched. Its animation instance's two reads of the player
// (GetPlayerCameraManager and GetPlayerPawn) are answered by coop/creatures/served_player's look record, on a host or a
// guest. Game thread.

#pragma once

#include <cstdint>

namespace coop::furfur_gaze {

// HOST: whether the Furfur's graph has the four rendered reads and the hook took them. False, said once, and the lane
// haunts no guest.
bool CanServe(void* furfur);

// HOST: a showing that haunts guest `slot` begins; until Drop its two reads are answered by that guest's view, whoever
// is gone from then.
void Watch(void* furfur, uint8_t slot);

// HOST: the showing is over.
void Drop(void* furfur);

// HOST: whether the watched guest's aim has been within 60 degrees of it at any moment of the last 0.5 s. False when it
// is not watched.
bool Sees(void* furfur);

// HOST, per tick: each watched showing's view is sampled, and one whose Furfur is gone is dropped.
void Tick();

// Whether the hook is armed.
bool Armed();

// The Furfur's eyes on this screen look at `slot`'s player: its animation's two reads answer that puppet; for this
// machine's own player they run as written. No-op while its animation instance is not up.
void LookAt(void* furfur, uint8_t slot);

// Session end: every watch goes and the hook is disarmed.
void Clear();

// For the drill (coop/dev/furfur_drill): how many `sens` reads this Furfur's showing has had answered, and the last
// answer. False when none.
bool DevSens(void* furfur, uint32_t& answers, bool& last);

}  // namespace coop::furfur_gaze
