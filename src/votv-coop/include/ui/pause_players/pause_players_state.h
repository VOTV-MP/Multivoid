// ui/pause_players/pause_players_state.h -- what the Players page's parts read without reaching the root that assembles them.
//
// The page is a stack: the model, the pool and these facts at the bottom, the parts (band, button, details,
// status) next, the page's build over them and the edges (pause_players.cpp) on top. A part never calls a sibling or the edges;
// what it needs to know of the others is here. Game thread.

#pragma once

namespace ui::pause_players::page_state {

// Whether the page is built and whether it is shown, each read after the identity check (a dead menu or page root is dropped
// first). The edges register the two reads at Install: the identity and the owner are theirs, and the check can take the
// widget side of every part down, which a part must not reach by name. Both read false before they are registered.
using Probe = bool (*)();
void SetPageProbes(Probe live, Probe shown);
bool PageLive();
bool PageShown();

// Whether the action band shows a button now: the band writes it at each refresh, the details' description reads it.
void SetBandAnyShown(bool on);
bool BandAnyShown();

}  // namespace ui::pause_players::page_state
