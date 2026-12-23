// coop/dev/pi3_drill.h -- [dev] the PI-3 drill: a creature or prop spawned at a still peer's puppet is not served as
// this machine's player, and the machine-global verbs it would run (a save, a quit, a travel, a camera turn, a 2D
// sound) are not reached. One arm per run, set on BOTH peers by pi3_drill (wisp_w, wisp_o, wisp_p, kelura, orborb,
// orbbirth, grunt, control, client, mirror), which makes one peer the spawner and the other the still peer.

// The spawner walks away from the still puppet with the bot director, turns its camera to it, waits for it to stand
// still, spawns the site AT it with the observer armed (pi3_observer.h) and judges the records against the arm's table
// once the arm's horizon has passed since the first contact; the still peer arms first and reports. Every verb that
// would save, quit or travel is cancelled by the observer. `control` spawns at the spawner's OWN pawn (served);
// `client` has the client spawn at the host's puppet, then at its own pawn (a reading). `orbbirth`: the host holds an
// orb far from both, and the client's mirror of it must not end the client's game at its birth (its verdict and DONE).
// `mirror`: the host spawns the white, then the black wisp on the client, whose own player touches its mirror of each;
// the client judges that no save and no quit is reached (pi3_mirror_arm.cpp).

// Lines: [PI-3] observer live / ARMED / STILL / seen / PASS / FAIL / BROKEN / VOID / ABANDONED / MP-1 reading / DONE,
// orbbirth's SPAWNED / host stamp failed / HOLD lost, mirror's pi3-mirror and `rig: VERDICT pi3-mirror`. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pi3_drill {

// Register the observer's watches and hooks when the row is on. Idempotent.
void Install(coop::net::Session* session);

// The pump tick's entry: a latched read when the row is off.
void Tick(coop::net::Session* session);

// Session end: a spawner mid-arm says ABANDONED peer-lost (not one holding an orbbirth site), a still peer lets go;
// the observer disarms.
void OnDisconnect();

}  // namespace coop::dev::pi3_drill
