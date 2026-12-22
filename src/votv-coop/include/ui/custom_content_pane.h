// ui/custom_content_pane.h -- the F1 > Custom content > From servers content pane.
//
// The way back to the window about the server the player is in and the remembered servers. This client's own say over the
// custom content a host offers (content.custom) is a row of Settings > Multiplayer: Custom content. A local preference: the host serves
// its own content whatever it says. Render thread.

#pragma once

namespace ui::custom_content_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::custom_content_pane
