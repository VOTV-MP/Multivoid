// coop/player/vidcam_hint.h -- a video recording's start says how it stops. A dropped camera keeps recording, and while
// it records the game counts an event as running, so the pause menu's Save stays off. The record button of the camera's
// own screen (right click with the camera in hand) stops it, and so does Alt with the held use on a camera put down (hold
// Alt, hold use until the action menu opens, let use go); a click or a held use without Alt only pauses it. The first
// recording of a run of the game says the first way, as a row of the game's hint feed naming the key of the player's
// "rotate" action, which opens that screen. The overlay is read when the game changes it: a watch on the camera manager's
// updUI, the one function that writes the overlay's visibility.

#pragma once

namespace coop::vidcam_hint {

// Register the watch on the manager's updUI once the script gate stands, and read the overlay once then.
// Idempotent; safe every frame. Game thread, the frame tail.
void Install();

}  // namespace coop::vidcam_hint
