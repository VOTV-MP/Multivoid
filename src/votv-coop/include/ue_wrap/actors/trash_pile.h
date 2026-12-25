// ue_wrap/actors/trash_pile.h -- the dispenser pile (AtrashBitsPile_C): its two counts and the vacuum's verb.

#pragma once

#include <cstdint>

namespace ue_wrap::trash_pile {

// The collect counters, amountA and amountB (raw int32); the count the pile shows is their sum, formatted live by lookAt, so
// a raw write needs no refresh verb. False for any other actor. Game thread.
bool ReadAmounts(void* pile, int32_t& a, int32_t& b);
bool WriteAmounts(void* pile, int32_t a, int32_t b);

// The pile's own `vacuumed` body: it takes one bit, spawns the item in the pile's bounds and ends the pile at the last
// bit. False when the call could not run. Game thread.
bool CallVacuumed(void* pile);

}  // namespace ue_wrap::trash_pile
