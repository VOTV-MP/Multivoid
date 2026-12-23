// ui/camera_key.h -- the free camera's key (ui/mod_keys, Home unless the player gave another or none): a press turns
// the camera (coop/dev/freecam) on and off. It is taken only when it will act: cheats on, the free camera's right held
// by this machine, no other function of the mod on the key, and no text field taking it; otherwise it goes on to the
// game.

#pragma once

namespace ui::camera_key {

// A fresh press of the camera's key, `vk`, on the window procedure's thread (ui/window_filter). True: it is taken.
bool OnPress(unsigned vk);

}  // namespace ui::camera_key
