// coop/dev/mute_drill.h -- [dev] DOES A MUTE HOLD, IS IT TOLD, AND CAN A PLAYER BE MADE TO SHOW THEIR PLATE?
//
// Three games with `mute_drill` on: the host (H), client A in slot 1 and client B, which the rig starts once A has
// joined. A leaves and comes back once: at H's line `mute-drill: REJOIN A` the rig starts A again with
// mute_drill_life=2. H conducts and alone says `rig: VERDICT mute-drill PASS|FAIL|INVALID`; A and B judge their own
// screens and answer by drill markers, which a mute does not stop. The legs are the step tables in
// mute_drill_host.cpp and mute_drill_players.cpp. Every mute has an end. H lifts a client's mute and returns its
// permission once it knows the client's id (A when it arms, B when B has joined), and again at every ending.
// `mute_drill=picture` (H and A) shoots the screens instead. Reds (H and A, ending after the first muted leg):
// mute_drill_red=gate passes every gate, =plate draws a plate as asked.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::mute_drill {

// Once, from the harness at boot, before any session: reads the drill's rows. The second life hides its plate here.
void Install();

// Once per pump frame tail. One compare when the row is off.
void Tick(coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's script, `joined` a client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::mute_drill
