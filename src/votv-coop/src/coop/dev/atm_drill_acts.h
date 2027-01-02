// coop/dev/atm_drill_acts.h -- what the drills of a guest's money items share at an ATM: the nearest one, the places by it,
// its bill list, the use of the held item on it and the player's pickup of a thing of the host's world. A private header of
// coop/dev/atm_drill.cpp and coop/dev/money_drill*.cpp (src tree, not include/). Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::atm_drill_acts {

inline constexpr float kStandCm = 100.f;  // the stand is this far out from the bill slot

// The ATM nearest `from`, from the object index; null with none.
void* NearestAtm(const ue_wrap::FVector& from);

// Out from the ATM's bill slot (withdraw_loc), on the side away from the machine.
ue_wrap::FVector StandOf(void* atm);

// A point by the stand: `out` farther from the ATM, `side` to its right, `up` above.
ue_wrap::FVector SpotBy(void* atm, float out, float side, float up);

// The screen's bill names, cheapest first; false when the screen's list does not read.
bool BillNames(void* atm, std::vector<std::wstring>& names);

// `holding_name` of the local player's hand, empty for none.
std::wstring HeldName(void* player);

// True when the hand holds the item `name` and the hand lane has announced its class to the host.
bool HandHolds(void* player, const std::wstring& name);

// The held item used on the ATM (playerUsedOn with the hand actor and holding_name); the item's actor goes to `used`.
bool UseHeld(void* atm, void* player, void** used);

// The player's pickup of `prop`, as its own use does it. True while the take is done or asked of the host; the caller waits
// for the hand to hold it.
bool TakeByHand(void* player, void* prop);

}  // namespace coop::dev::atm_drill_acts
