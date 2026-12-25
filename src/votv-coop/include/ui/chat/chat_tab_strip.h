// ui/chat/chat_tab_strip.h -- the chat's tabs over its lines, while the typing bar is up and the host's table has more
// than one (coop/comms/chat_tabs.h): one of the game's buttons per tab, named after its channel, with its unread lines in
// brackets. A part of the bar's surface, since the lines' surface takes no input. GAME THREAD only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ui::chat_tab_strip {

// A click on the tab of the channel `tab`.
using Clicked = void (*)(uint16_t tab);

// A collapsed holder on `canvas`, the bar's, anchored at the screen's left middle: `leftPx` in from the edge, its bottom
// `risePx` above the middle, the tabs sharing `widthPx`. `tree` is the outer of its widgets. False when it did not build.
bool Build(void* canvas, void* tree, float widthPx, float leftPx, float risePx, Clicked clicked);

// The strip brought to the tabs as they are; writes only when they moved.
void Sync();

// Unbinds the clicks and drops the widgets, which are the bar's tree's.
void Forget();

// Dev: whether it shows, each tab's words as drawn, and which tab is painted open.
struct DrillView {
    bool shown = false;
    std::vector<std::string> labels;
    int open = -1;
};
DrillView ReadForDrill();

}  // namespace ui::chat_tab_strip
