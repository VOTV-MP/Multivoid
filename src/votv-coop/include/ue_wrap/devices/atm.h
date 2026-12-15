// ue_wrap/devices/atm.h -- engine access for the ATM (atm_C, and atm_stationary_C and atm_wall_C below it) and its
// screen (ui_atm_C, one per machine: mainGamemode.atm, which every ATM's `interface` points at).
//
// 0.9.0n: the screen's button runs count (withdrawCost = the sum of getBillCost(i) * the i-th count of `billist`, a
// TMap<FName,int32> of the bill types in a fixed order, each count 0..250), lib_C::addPoints(-withdrawCost), then the
// ATM's withdraw(list): `withdrawList` = list, `isBusy`, the hint "Withdrawing...", and a few seconds later each listed
// bill spawned at `withdraw_loc` as many times as its count. A held bill used on the ATM (playerUsedOn) looks up the
// player's `holding_name` in the screen's bill list, adds that bill's cost and destroys the player's `holding_actor`.
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no coop or network state. Game thread.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::atm {

// One entry of a bill list: the bill's prop name and its count.
struct Bill {
    reflection::FName name;
    int32_t count = 0;
};

// Whether `actor` is an ATM (atm_C or a class below it). False for null and while atm_C is not loaded.
bool IsAtm(void* actor);

// The ATM's screen (its `interface`), or null.
void* Screen(void* atm);

// Whether the ATM is running a withdrawal (`isBusy`). False when unread.
bool IsBusy(void* atm);

// The screen's bill list, read in its element order: false when the map does not read as a packed one (a free slot in it,
// or more than `maxBills` entries). ReadBillMap: the same read of a list held elsewhere, withdraw's own `list` parameter at
// `map` in its frame.
bool ReadScreenBills(void* screen, std::vector<Bill>& out, size_t maxBills);
bool ReadBillMap(const uint8_t* map, std::vector<Bill>& out, size_t maxBills);

// The counts written in place into the screen's bill list, in element order (`counts` must be exactly the list's length).
// False when the list does not read.
bool WriteScreenCounts(void* screen, const std::vector<int32_t>& counts, size_t maxBills);

// The screen's getBillCost for the bill at `index` of its list. False when the call does not run.
bool BillCost(void* screen, int32_t index, int32_t& cost);

// The ATM's withdraw, given the screen's own bill list as its `list`. False when the call does not run.
bool WithdrawScreenList(void* atm, void* screen);

// The ATM's playerUsedOn for `player` holding a bill named `name`, the player's holding_name set to it and its
// holding_actor cleared for the call (and both put back after), so the game's own body pays it and destroys no actor.
// False when the call does not run.
bool DepositAs(void* atm, void* player, const std::wstring& name);

}  // namespace ue_wrap::atm
