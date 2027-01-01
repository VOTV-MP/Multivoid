// coop/dev/furfur_drill.h -- [dev] the drill of the Furfur that haunts one player and stands on every screen
// (coop/creatures/furfur_haunt, the furfur_drill row): one arm a run, one verdict, 'rig: VERDICT furfur-<arm>'.
//
// The host stands the game's own Furfur near the haunted player (`chance` 1, `radius` drawn in, `delay` 1 s), lets its
// own `move` place it behind cover, and orders the guests about: face it, turn away, walk near, die, use the toilet.
// Red arms: coop/dev/furfur_red.h. Never on in play.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::furfur_drill {

// Each gameplay tick, game thread; a latched enum read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::furfur_drill
