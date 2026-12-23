// ui/host_tools/host_tools_world.h -- the window's World tab: the points, the clock and the snow, under folding headers. The
// host and a solo game have all three; a guest with the cheats right has Money alone. Points go through coop::cheats and the
// host judges them; the clock and the snow are the host's own acts. Game thread only.

#pragma once

#include <string>

namespace ui::host_tools {

class Tab;
Tab& WorldTab();

namespace world {

// [dev] For the drill, while the tab is built: the button of a preset step (null for an amount that has none), the points the
// tab shows (false before the first read) and whether the Clock section stands.
void* DevStepButton(int amount);
bool DevShownPoints(int& points);
bool DevClockShown();
int  DevShownSnow();   // what the snow's square shows: 1 ticked, 0 not, -1 never painted
// The number boxes and what each holds, the buttons beside them, and the snow's square.
enum class DevField { Amount, Day, Hour, Minute };
void* DevBox(DevField field);
std::string DevText(DevField field);
void* DevAddButton();
void* DevRemoveButton();
void* DevSetButton();
void* DevSnowButton();

}  // namespace world
}  // namespace ui::host_tools
