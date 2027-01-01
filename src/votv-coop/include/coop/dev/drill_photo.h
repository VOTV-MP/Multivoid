// coop/dev/drill_photo.h -- [dev] the photo a drill's player takes: mainGamemode_C::photo at the local player, which is
// what a camera's click calls on its taker's machine, with the flash unless the drill asks for none.

#pragma once

namespace coop::dev {

// Take one photo at the local player's place. False when the gamemode, the player or its verb did not read or
// the call did not run. Game thread.
bool TakeLocalPhoto(bool flash = true);

}  // namespace coop::dev
