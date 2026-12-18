// ui/voice_panel.h -- the voice-chat window. Opened with the V key
// (game-focus edge in the overlay WndProc). V opens the voice window and is
// independent of the tilde scoreboard. Rendered by imgui_overlay as its own
// interactive surface (it joins the input-capture set); the open state latches
// until V / the window's X closes it.
//
// What it holds: the mic meter, the mute toggle, the radio key (shown, not set), the voice range and every other player's volume.
// The voice settings (activation, threshold, gain, volume, devices) are rows of Settings > Voice chat in the game's own settings
// screen, and the four voice keys are rows of its Binds screen. Render thread only.

#pragma once

namespace ui::voice_panel {

void Toggle();
void Close();
bool IsOpen();
void Render();

}  // namespace ui::voice_panel
