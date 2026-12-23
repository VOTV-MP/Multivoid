// coop/player/plate_right.h -- this machine's side of the permission multivoid.plate.hide: whether the server
// lets this player hide their own nameplate, and the line that says it does not. The answer is display only:
// the host draws the plate (coop/player_handshake::ConformPlate) and the player's stored choice is never
// written. Game thread only.
#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::plate_right {

// Once, from the harness at boot, before any session: the process's one Session. The line is said when the right
// is first found missing, or is taken away, while the player's choice is to hide: at once in play, and when it is
// found before the own world is up, once that world comes up. At boot, since a joiner's bits arrive at the menu.
void Install(coop::net::Session* session);

// True only on a client of a running session whose bits have arrived and lack the right. False on the host, with
// no session and before the host's first answer.
bool DeniedHere();

// The line's msgid: the toast and the head of Settings > Multiplayer: Nameplates say the same.
const char* DeniedLine();

// Says the line in the hint feed.
void SayDenied();

// [dev] How many times this process has said the line, whatever the feed made of it: the feed folds a repeat of a
// refusal into the row that stands, so its rows do not count the sayings (coop/dev/mute_drill).
uint32_t DevSaidCount();

}  // namespace coop::plate_right
