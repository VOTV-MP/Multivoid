// ui/nameplate_pane.h -- the F1 > Appearance > Nameplate content pane: whether other players see this player's
// nameplate, and the colour of this player's nickname.
//
// Both are SYNCED preferences (a live change plus the Join byte or colour field for late joiners) and persisted in
// multivoid.ini. Render thread.

#pragma once

namespace ui::nameplate_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::nameplate_pane
