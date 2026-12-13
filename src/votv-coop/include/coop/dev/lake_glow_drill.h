// coop/dev/lake_glow_drill.h -- [dev] the lake glow is the host's roll (`[dev] lake_glow_drill=glow|join|roll`, every peer;
// coop/interactables/interactable_sync's lake glow channel, coop/world/spawn_authority's row). Slot 1 is the client under
// test; the host judges and says `rig: VERDICT lakeglow PASS|FAIL|INVALID`.
//   glow: the host turns its glow on (the glow's own SetActive); slot 1's copy must read on. Red: lake_glow_off on the
//     host (the state is not sent: FAIL).
//   join: the host's glow is on before slot 1 is in the world; slot 1's copy must read on once it has joined. It has no red
//     of its own: the join is the interactable channels' own connect replay, which this change does not alter.
//   roll: slot 1 calls its own gamemode's ticker_lakemonsert, which must be refused. Red: lake_glow_roll_off on slot 1
//     (the row is left out of the table and the roll runs: FAIL).
// The glow and join arms MUTATE the world (the host's glow turned on). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::lake_glow_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::lake_glow_drill
