// ui/nameplate_widget.h -- the nameplate above each remote player, as the game's own UMG: one UserWidget per peer slot on
// the viewport, placed every game tick at the head the snapshot projected.
//
// The facts come from coop::nameplate (its Update projects each puppet's head, the distance fade and scale, the
// occlusion, the health, the ping, the voice icon, the nick colour); this module is the view of them: a nick, the ping
// and the voice badge on one row, the health bar under it, drawn by Slate in the game's own font with the system's faces
// behind it. A plate is built the first time its slot is on screen (a build that fails is tried again after two seconds),
// written only where a value changed (the position when it moved half a pixel), collapsed when it has nothing to show, and
// dropped with the world it was built in, which the world identity announces. GAME THREAD only.

#pragma once

#include <cstdint>

namespace ui::nameplate_widget {

// Brings every plate to the snapshot coop::nameplate::Update just published. Called from the frame tail right after Update.
void Tick();

// [dev] The widgets of one slot's plate, for the nameplate drill to read what the engine holds. `shownTicks` counts the ticks
// the plate has been placed and visible since it was built.
struct Parts {
    void*    root = nullptr;
    void*    nick = nullptr;
    void*    bar = nullptr;
    uint32_t shownTicks = 0;
};
// False when the slot has no live plate. Game thread.
bool PartsOf(int slot, Parts& out);

}  // namespace ui::nameplate_widget
