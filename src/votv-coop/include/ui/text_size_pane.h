// ui/text_size_pane.h -- the F1 > Interface > Text and size content pane: the overlay font of each surface and the
// UI size.
//
// A combo sets a ui.font.<role> row and the slider sets ui.scale; the render thread applies the row on its next
// frame. Render thread.

#pragma once

namespace ui::text_size_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::text_size_pane
