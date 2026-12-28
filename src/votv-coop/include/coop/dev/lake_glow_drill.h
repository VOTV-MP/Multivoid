// coop/dev/lake_glow_drill.h -- [dev] the lake glow is the host's roll (`[dev] lake_glow_drill=glow|join|roll`, on the host
// and slot 1; coop/world/lake_glow_sync, coop/world/spawn_authority's row). The host judges and says
// `rig: VERDICT lakeglow PASS|FAIL|INVALID`.
//   glow: the host turns its glow on by the glow's own SetActive; slot 1's copy must read on.
//   join: the host's glow is on before slot 1 is in the world; slot 1's copy must read on once it has joined.
//     Red of both: event_cue_send_off on slot 1 (no lane there takes a cue: FAIL).
//   roll: slot 1 calls its own gamemode's ticker_lakemonsert, which must be refused. Red: lake_glow_roll_off on slot 1
//     (the row is left out of the table and the roll runs: FAIL).
// The glow and join arms MUTATE the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::lake_glow_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::lake_glow_drill
