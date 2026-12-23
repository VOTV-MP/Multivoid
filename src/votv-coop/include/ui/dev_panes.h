// ui/dev_panes.h -- the developer menu's panes: the controls behind the entries of the menu's tree
// (ui/dev_menu.cpp), which shows them under the dev switch. Their text is a developer's and is not translated.
// What a player or a host uses (items, points, events, the world, creatures, the free camera) is in the Tools
// window (ui/host_tools), not here: these are the diagnostics. Render thread, inside the overlay's frame, as
// the menu draws them.

#pragma once

namespace ui::dev_panes {

void RenderStaminaLow();
void RenderObjectOverlay();
void RenderRagdollBones();

}  // namespace ui::dev_panes
