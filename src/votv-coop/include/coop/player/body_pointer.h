// coop/player/body_pointer.h -- another player's body does not stop this player's click on a screen.
//
// A device's screen is clicked by the player's pointer component (WidgetInteraction), a line from the camera over the Camera
// channel that a player's capsule and body mesh block. The game never has a second body there; here one between the camera and
// the screen took every click. While the local player is in a screen the other bodies let that channel through, and on leaving
// each gets its own answer back, since the game's guns and beams trace the same channel. Game thread.

#pragma once

namespace coop::body_pointer {

// Whether the local player is in a device's screen: acts on a change alone, so device_occupancy says it each tick.
void InScreen(bool in);

// A puppet's body was made, all its parts with it: let through at once if the local player is in a screen.
void OnBodyMade(void* actor);

// The session ended.
void OnDisconnect();

}  // namespace coop::body_pointer
