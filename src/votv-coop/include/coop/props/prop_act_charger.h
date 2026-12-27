// coop/props/prop_act_charger.h -- the battery charger's four slots, as a family of prop_act (coop/props/prop_act_families): the host's.
//
// The charger (prop_batteryCharger_C) keeps a charge per slot (`b1`..`b4`, -1 an empty one) and the number of filled ones
// (`plugged`). Action 4 on a slot runs its `putIn`: a held accumulator is destroyed and its `energy` goes into an empty slot; a
// filled one gives a new accumulator to the player's inventory. All of it was the presser's own copy's. A client's press is
// cancelled where it enters and asked of the host, which judges and reserves; the asker's copy replays the game's own body (its
// hand and its inventory are its own) and commits, and only then do the host's slots change. The slots are the family's state:
// told at each change, as they charge in the steps the change test tells apart, and in a joiner's snapshot. The mains cord is
// coop/interactables/cord_sync's, so each copy's own tick charges and lights beside the host's. Game thread.
#pragma once

namespace coop::prop_act_charger {

inline constexpr int kSlots = 4;

// The charges of a charger's slots, -1 an empty one. False when they do not read. For the [dev] charger drill.
bool ReadSlots(void* charger, float (&out)[kSlots]);
// The red of the drill (charger_gate_off): a client's press runs on its own copy, unasked, as it did before this family.
bool GateOff();

}  // namespace coop::prop_act_charger
