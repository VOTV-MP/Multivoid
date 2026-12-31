// coop/dev/drill_photo.h -- [dev] the photo a drill's player takes: mainGamemode_C::photo at the local player,
// with the flash, which is what a camera's click calls on its taker's machine.

#pragma once

namespace coop::dev {

// Take one photo at the local player's place. False when the gamemode, the player or its verb did not read or
// the call did not run. Game thread.
bool TakeLocalPhoto();

}  // namespace coop::dev
