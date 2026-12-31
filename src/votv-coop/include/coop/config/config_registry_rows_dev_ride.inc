// coop/config/config_registry_rows_dev_ride.inc -- the [dev] rows of the ride drill (coop/dev/ride_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ride_drill, "ride_drill", "dev", "off", "off|ride|beam|all", "VOTVCOOP_RIDE_DRILL",
    "Drill (host and slot 1), a prop a player rides or its physgun holds (coop/dev/ride_drill.h): slot 1 drives a sled, a "
    "swing seat and a swivel seat in turn (ride), or lifts a box 15 m away by a physgun (beam). The host's copy must be where "
    "slot 1's is. all runs ride's three and then beam in one game. "
    "The host says 'rig: VERDICT ride'. Reds: ride_red. MUTATES the world.")
CFG_STRING(ride_red, "ride_red", "dev", "off", "VOTVCOOP_RIDE_RED", false,
    "Red arms of the ride drill, off or words parted by `+`, set on both peers: "
    "ride, on both peers, a ridden prop is not claimed (the host's own leg on the sled is left out); tool, on slot 1, a "
    "physgun's hold is not; "
    "still_end, on slot 1, a synced prop's row waits for the body's sleep even with a player beside it; "
    "reach, on the host, that hold is judged by a hand's reach; coast, on the host, a ride's and a hold's claim is refused "
    "over a coasting row; keep, on the host, its own ride's claim is not let go. The verdict is 'rig: VERDICT ride FAIL -- "
    "steps: ' and the cases that failed; coast and keep end the run at their own case, under its name.")
