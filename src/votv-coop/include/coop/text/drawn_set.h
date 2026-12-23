// coop/text/drawn_set.h -- the characters the game's fonts draw in a name, which decides whether two
// names look alike.
//
// The table holds every character that BOTH fonts a name is shown in (font_ui and font_terminal)
// draw, with the game's fallback face behind them and the Windows faces font_letters writes in front
// (ue_wrap/engine/font_letters). drawn_ranges.inc is generated from the faces themselves, never
// hand-edited.
//
// It is a BUILD CONSTANT, not read from the machine at run time: the same names give the same answer
// on every host, whichever Windows fonts that host has.
#pragma once

#include <cstdint>

namespace coop::text {

// Is `cp` drawn in every font a name is shown in? The predicate the nickname arbiter folds against.
bool DrawnInAName(uint32_t cp);

// Asserted at boot beside the repertoire selftest: the table's shape and the membership facts the
// name fold depends on.
bool RunDrawnSetSelftest();

}  // namespace coop::text
