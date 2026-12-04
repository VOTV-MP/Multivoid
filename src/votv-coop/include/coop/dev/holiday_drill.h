// coop/dev/holiday_drill.h -- [dev] the world's holidays are the host's (`[dev] holiday_drill=join|broom|atv` on both peers;
// VOTVCOOP_HOLIDAY_DRILL; one host, one client; the host's world.holidays left at auto). The host forces the OPPOSITE of its own
// date's four holiday flags for the session through the row (so the client's own date can never give the same answer), says it to
// each ready client with a marker (drill_marker kHolidays), and the client judges at an event, said as
// `rig: VERDICT holiday-<arm> PASS|FAIL|INVALID -- <why>`; a bound only says INVALID, and nothing runs after a verdict.
//   join  -- at the client's world-ready (after its begin-play chain and its loaded objects) its gamemode's four flags equal the set.
//            Red holiday_sync_off on the client: its setJolly runs its own date's logic, and the leg says FAIL.
//   broom -- both peers put the sandbox mode in force; the host (halloween in the set) spawns a witch broom, whose check (a Delay(0) after its begin play) ends
//            it in story mode or without isHalloween. At the post of the client's mirror's check the broom is alive: PASS; ended
//            (pending kill): FAIL "the broom ended itself on the client". Red holiday_sync_off.
//   atv   -- at the client's world-ready every ATV holds the set's april1st. Red holiday_atv_off on the client.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::holiday_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the drill starts afresh for the next one.
void OnDisconnect();

}  // namespace coop::dev::holiday_drill
