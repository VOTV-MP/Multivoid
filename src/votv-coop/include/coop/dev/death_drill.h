// coop/dev/death_drill.h -- [dev] a client's death as the others see it, and the revive after a game-over sequence
// (coop/player/death_revive, coop/player/local_streams). death_drill=deadbit|gameover on the host and client 1.
// deadbit: slot 1 dies by its own `kill`, which sets `dead` and leaves its health; the host must read slot 1 dead
// (Registry::LifeOf) before slot 1 says it is revived, and the host says the verdict `rig: VERDICT death`. Red:
// pose_dead_bit_off on the client (its pose carries no dead bit, so the host reads the health alone).
// gameover: slot 1 stands in the open, the host sets the clock to 08:00 and spawns the Bad Sun, and slot 1's health
// goes to 10 once its sun copy lives, so the sun's own damage kills it and spawns the game-over text sequence
// (gameover_C). After the revive a 3 m walk by the bot director; at its end slot 1 judges: the sequence ran, the walk
// arrived, no game-over or black screen is on its viewport, no sequence is left and the game is not paused. Red:
// death_gameover_off on the client (the revive neither waits for the sequence nor takes its screen down).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::death_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::death_drill
