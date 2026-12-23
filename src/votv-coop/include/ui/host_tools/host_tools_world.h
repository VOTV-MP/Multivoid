// ui/host_tools/host_tools_world.h -- the window's World tab: the points, the clock and the snow, under folding headers. The
// host and a solo game have all three; a guest with the cheats right has Money alone. Points go through coop::cheats and the
// host judges them; the clock and the snow are the host's own acts. Game thread only.

#pragma once

namespace ui::host_tools {

class Tab;
Tab& WorldTab();

namespace world {

// [dev] For the drill, while the tab is built: the button of a preset step (null for an amount that has none), the points the
// tab shows (false before the first read) and whether the Clock section stands.
void* DevStepButton(int amount);
bool DevShownPoints(int& points);
bool DevClockShown();

}  // namespace world
}  // namespace ui::host_tools
