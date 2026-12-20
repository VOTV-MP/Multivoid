// ui/voice_panel.h -- the voice-chat window. Opened with the V key
// (game-focus edge in the overlay WndProc). V opens the voice window. Rendered by imgui_overlay as its own
// interactive surface (it joins the input-capture set); the open state latches
// until V / the window's X closes it.
//
// What it holds: the mic meter, the mute toggle, the radio key (shown, not set) and the voice range. Each player's volume is on the pause menu's Players page.
// The voice settings (activation, threshold, gain, volume, devices) are rows of Settings > Multiplayer: Voice chat in the game's own settings
// screen, and the four voice keys are rows of its Binds screen. Render thread only.

#pragma once

namespace ui::voice_panel {

void Toggle();
void Close();
bool IsOpen();
void Render();

}  // namespace ui::voice_panel
