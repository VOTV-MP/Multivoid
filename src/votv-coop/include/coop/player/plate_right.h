// coop/player/plate_right.h -- this machine's side of the permission multivoid.plate.hide: whether the server
// lets this player hide their own nameplate, and the line that says it does not. The answer is display only:
// the host draws the plate (coop/player_handshake::ConformPlate) and the player's stored choice is never
// written. Game thread only.
#pragma once

namespace coop::net { class Session; }

namespace coop::plate_right {

// From subsystems at bring-up: the process's one Session, and one bits observer (added once) that says the
// line when the right is first found missing, or is taken away, while the player's choice is to hide.
void Install(coop::net::Session* session);

// True only on a client of a running session whose bits have arrived and lack the right. False on the host,
// solo, in the menu and before the host's first answer.
bool DeniedHere();

// The line's msgid: the toast and the head of Settings > Multiplayer: Nameplates say the same.
const char* DeniedLine();

// Says the line in the hint feed.
void SayDenied();

}  // namespace coop::plate_right
