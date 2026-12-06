// coop/props/prop_act_stock.h -- the stock (a family of prop_act, coop/props/prop_act_families): props that hold a count, a fill or
// a list the host keeps (a scuba mask's tank, a brick stack, a toilet roll, a compost bucket, a copper wire, a Firetank gas tank, a
// disc box, a pumpkin pie, a shrimp bowl, a gamer yogurt, a librarian candle, a pizza). Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_stock {

// The wire kind of the stock's state (a fork-only kind, clear of upstream's own).
inline constexpr uint8_t kStateKind = 203;

// A disc box's list of USB stick kinds (each 0..kMaxDiscKind, at most 20): read off `box` into `kinds`, and written from them (its
// own gen redraws it). False for a prop with no list.
inline constexpr int32_t kMaxDiscKind = 2;
bool ReadDiscs(void* box, int32_t* kinds, int32_t& n);
bool WriteDiscs(void* box, const int32_t* kinds, int32_t n);

}  // namespace coop::prop_act_stock
