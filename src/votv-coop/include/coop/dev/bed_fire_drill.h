// coop/dev/bed_fire_drill.h -- [dev] a client's cigarette fire in the bed is the host's (`[dev] bed_fire_drill=ask|forged`,
// every peer; coop/world/bed_fire). Slot 1 is the client under test; the host judges and says
// `rig: VERDICT bedfire PASS|FAIL|INVALID`, and slot 1 may say FAIL or INVALID of its own steps.
//   ask: slot 1 walks to its nearest bed, lies down in it and lights a cigarette, whose first tick runs as its player
//     sleeps until its own roll makes the fire. PASS: the fire was refused at its birth and asked of the host, the host
//     started it on its own bed, and slot 1 holds its copy and no fire of its own. Red: bed_fire_off on slot 1 (its own
//     fire stays and no ask comes: FAIL at the host).
//   forged: slot 1, awake, asks a fire. PASS: the host refuses it. Red: bed_fire_judge_off on the host (the fire starts:
//     FAIL).
// It MUTATES the world (a cigarette and a fire; slot 1's health is put back after each tick). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bed_fire_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::bed_fire_drill
