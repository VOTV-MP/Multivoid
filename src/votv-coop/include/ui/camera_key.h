// ui/camera_key.h -- the free camera's key (ui/mod_keys, Home unless the player gave another or none): a press turns
// the camera (coop/dev/freecam) on and off. It is taken only when it will act: cheats on, the free camera's right held
// by this machine, no other function of the mod on the key, and nothing holding the key from the camera; otherwise it
// goes on to the game. A press that would start a flight is the game's under the pause menu, a dialog or window of the mod
// or a join's cover, and where the game owns typed text; under the Tools window, and while the camera flies, only a text
// field takes it.

#pragma once

namespace ui::camera_key {

// A fresh press of the camera's key, `vk`, on the window procedure's thread (ui/window_filter). True: it is taken.
bool OnPress(unsigned vk);

}  // namespace ui::camera_key
