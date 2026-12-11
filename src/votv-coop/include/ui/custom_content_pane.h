// ui/custom_content_pane.h -- the F1 > Custom content > From servers content pane.
//
// This client's own say over the custom content a host offers (content.custom, live), the way back to the window
// about the server it is in, and the remembered servers. A local preference: the host serves its own content whatever
// it says. Render thread.

#pragma once

namespace ui::custom_content_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::custom_content_pane
