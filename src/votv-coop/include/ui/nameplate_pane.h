// ui/nameplate_pane.h -- the F1 > Appearance > Nameplate content pane: the colour of this player's nickname.
//
// A SYNCED preference (a live change plus the Join colour field for late joiners) persisted in multivoid.ini. Whether other
// players see the nameplate is a row of Settings > Multiplayer interface. Render thread.

#pragma once

namespace ui::nameplate_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::nameplate_pane
