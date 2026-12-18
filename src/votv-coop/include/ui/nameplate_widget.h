// ui/nameplate_widget.h -- the nameplate above each remote player, as the game's own UMG: one UserWidget per peer slot on
// the viewport, placed every game tick at the head the snapshot projected.
//
// The facts come from coop::nameplate (its Update projects each puppet's head, the distance fade and scale, the
// occlusion, the health, the ping, the voice icon, the nick colour); this module is the view of them: a nick, the ping
// and the voice badge on one row, the health bar under it, drawn by Slate in the game's own font with the system's faces
// behind it. A plate is built the first time its slot is on screen, written only where a value changed (the position
// every tick), collapsed when it has nothing to show, and dropped with the world it was built in. GAME THREAD only.

#pragma once

namespace ui::nameplate_widget {

// Brings every plate to the snapshot coop::nameplate::Update just published. Called from the frame tail right after Update.
void Tick();

}  // namespace ui::nameplate_widget
