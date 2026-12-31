// coop/moderation/lightning_verdict.h -- the host strikes a player with lightning: once at a press, or as many times as the list
// owes them (coop/moderation/lightning_list), whenever they stand under the open sky. Slot 0 is the host, a player like the others.
//
// Each strike is the game's own lightningStrike_C, borne in the host's world at the player's feet
// (coop/world/weather_lightning::StrikeFor): its blast and damage are the host's, and every player sees and hears it. An owed
// player first spends a whole minute under the open sky, counted anew when they go under a roof before it is over (a moment
// under a branch is not a roof). Then, while nothing stands over them, they are struck once in about a second and a half, two
// owed players in turn; under a roof, dead, or on another map, what is left waits until they stand outside again, with no
// second minute. A player who left the game, or is owed anew, has their minute before them again. A strike is taken off the list before it falls, so a game that ends between the two owes one less and never one more.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::lightning_verdict {

// Store the session. Safe to call every load tick. Game thread.
void Install(coop::net::Session* session);

// HOST: the owed strikes, looked at four times a second. Game thread.
void Tick();

enum class Answer : uint8_t { Struck, NotHere, Dead, NoStrike };

// HOST: one strike now, roof or no roof, at the player in `slot`. NotHere: they are not in the world, or on another map.
// Game thread.
Answer StrikeNow(int slot);

// HOST: how many strikes the player in `slot` is owed; Owe sets that number, 0 takes them off the list. Game thread.
int  OwedTo(int slot);
void Owe(int slot, int strikes);

void OnDisconnect();

namespace dev {
// Whether the player in `slot` stands under the open sky, as Tick judges it.
bool UnderOpenSky(int slot);
}  // namespace dev

}  // namespace coop::lightning_verdict
