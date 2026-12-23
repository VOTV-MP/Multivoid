// coop/text/case_fold.h -- simple lowercase, over the letters this build draws.
//
// Owned here, beside repertoire.h and drawn_set.h, because it answers the same kind of question --
// something about the set of codepoints this build can put on screen. Its table is generated over
// the cased pairs ImGui's atlas or the game's fonts draw, so what FOLDS cannot fall behind what
// RENDERS.
//
// That coupling is the whole point. A hand-written table covering ASCII, Latin-1 and Cyrillic is
// correct only for the alphabet of the day it is written, and a wider one breaks it with no
// symptom: a Greek nickname stops colliding with its own lowercase. Nothing folds WRONG --
// incomplete, never incorrect, which is why there is nothing to grep for.

#pragma once

#include <cstdint>

namespace coop::text {

// Simple 1:1 lowercase, restricted to pairs where BOTH codepoints are drawn by
// ImGui's atlas or the game's fonts. Returns `cp` unchanged when it is uncased or
// the pair is not in the table.
//
// Deliberately a compiled table and not LCMapStringW: this feeds an AUTHORITY
// decision, and an authority whose answer comes from the OS is one that can
// differ between two machines running the same build.
uint32_t CaseFold(uint32_t cp);

// Rows for the boot selftest. POSITIVE on purpose: a generated table that
// arrives EMPTY folds nothing, and "nothing collided" is what a healthy lobby
// looks like too -- there is no negative symptom to grep for.
bool RunCaseFoldSelftest();

}  // namespace coop::text
