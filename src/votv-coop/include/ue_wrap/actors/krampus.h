// ue_wrap/actors/krampus.h -- engine access for the Krampus (npc_krampus_C). Engine-wrapper layer (principle 7):
// reflected reads, writes and calls, with no gameplay, network or coop state. Game thread. Implementation:
// src/ue_wrap/actors/krampus.cpp.

#pragma once

namespace ue_wrap::krampus {

// The hint the class's BeginPlay raises as it arrives, "Krampus is here", on this machine's own HUD. False when the
// game's library did not take it. Game thread.
bool ShowArrivalHint(void* krampus);

// `stabPlayer`, the player the class's stabs punch: null before its first hunt. Read puts it in `player`. False when
// the class has no such property. Game thread.
bool ReadStabPlayer(void* krampus, void*& player);
bool WriteStabPlayer(void* krampus, void* player);

}  // namespace ue_wrap::krampus
