// ui/chat/chat_emoji_grid.h -- the emoji to click: eight columns of the game's own brushes with the hovered name under them,
// in a panel the typing bar shows and hides. GAME THREAD only.

#pragma once

#include <string>

namespace ui::chat_emoji_grid {

// A click on an emoji.
using PickFn = void (*)(const std::string& name);

// The panel with a cell for every emoji of the table, collapsed, at the end of `parent` (a vertical box), `tree` the outer
// of its widgets. False when it did not build, with nothing left in `parent`.
bool Build(void* parent, void* tree, float textPx, PickFn onPick);

// The panel was built and not forgotten since.
bool Built();

void Show(bool shown);
bool Shown();

// Drops the panel's widgets. They are the caller's tree's.
void Forget();

}  // namespace ui::chat_emoji_grid
