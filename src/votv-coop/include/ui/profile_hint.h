// ui/profile_hint.h -- the line that tells a player who has set nothing of his own where his nickname, its colour and his skin
// are chosen. Shown by the Host this game window and by the server browser while no server is picked.

#pragma once

namespace ui::profile_hint {

// Whether none of net.nick, nick.color and the skin is the player's own choice: the name and the colour read their row's
// default, and the skin is one the mod rolls for a new player (one of those chosen on purpose reads the same). Reads the settings
// file: for a screen being shown, never per frame.
bool Due();

// The line, as its catalogue msgid.
const char* Text();

}  // namespace ui::profile_hint
