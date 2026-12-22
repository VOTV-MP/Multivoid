// ui/game_icons.h -- the game's own icons the mod's UMG surfaces draw, loaded by path and held here.

#pragma once

namespace ui::game_icons {

enum class Icon : int { Hunger, Sleep, Speaking, Muted, Count };

// The game's texture for `icon`, loaded on its first use and again if the collector took it; null when it does not load.
// Game thread only.
void* Texture(Icon icon);

}  // namespace ui::game_icons
