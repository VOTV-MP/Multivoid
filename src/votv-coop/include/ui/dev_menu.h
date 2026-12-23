// ui/dev_menu.h -- the developer's ImGui menu: the diagnostics, in a tree.
//
// One ImGui window: a left nav tree (Category > SubCategory) + a right content pane of the selected
// subcategory's controls. [dev] dev_menu_key opens it, and the tree shows only under the dev switch
// ([dev] devkeys); with nothing picked it names the graphics API the session runs on. The host's and the
// players' tools are in the Tools window (ui/host_tools). Each feature module exposes a plain function the
// menu calls -- no gameplay/network logic lives here (principle 7).
//
// Rendered every frame by ui::imgui_overlay while the menu is visible.

#pragma once

namespace ui::dev_menu {

// Build the menu window (called inside the overlay's ImGui frame, render thread).
void Render();

// Pick one pane, named as the tree names it ("Diagnostics", "Vitals"). For the autonomous harness,
// which cannot click: the next Render of the open menu selects it, under the dev switch. Any thread.
void RequestSelect(const char* category, const char* sub);

}  // namespace ui::dev_menu
