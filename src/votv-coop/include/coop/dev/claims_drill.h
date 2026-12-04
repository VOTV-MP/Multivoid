// coop/dev/claims_drill.h -- [dev] the claims base: a claim held by a lane, ended by the host, bounded by its class and its bucket
// (`[dev] claims_drill=lane|end|bound|refuse|classes|flood` on both peers; VOTVCOOP_CLAIMS_DRILL). One host, one client whose lane
// "drill" claims the keys the leg names. Each verdict is decided where the claim table changes, as the observer of
// coop/interactables/device_occupancy.h (dev::SetObserver) says it, with a marker (drill_marker kClaims) ordering the two peers;
// a bound only says INVALID. Each leg says `rig: VERDICT claims PASS|FAIL|INVALID -- <why>`, and nothing runs after a FAIL.
//   lane -- the screen of `laptop` closes with the lane holding the claim: the table still names the client until the lane drops
//           (red claims_lane_off). end -- the host's claims_end_now asks the holder to end and the lane answers before the bound
//           (red: claims_ignore_end on the client). bound -- the same with claims_ignore_end: the host ends the claim after its
//           bound and the client loses it (red claims_bound_off). refuse -- a key of no class is refused (red claims_refuse_off).
//   classes -- a class of one row refuses a second key; an age cap asks the holder to end; with claims_ignore_end the bound ends
//           it and the re-claim inside the cooldown is refused (red claims_cooldown_off). flood -- 50 claims in one tick are
//           held to the budget's burst (red claims_bucket_off), then 20 spaced claims meet the 16-row cap (red claims_rowcap_off).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::claims_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the walk is cancelled and the drill's state starts afresh.
void OnDisconnect();

}  // namespace coop::dev::claims_drill
