// coop/config/config_registry_rows_dev_ride.inc -- the [dev] rows of the ride drill (coop/dev/ride_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ride_drill, "ride_drill", "dev", "off", "off|ride|beam", "VOTVCOOP_RIDE_DRILL",
    "Drill (host and slot 1), a prop a player rides or its physgun holds (coop/dev/ride_drill.h): slot 1 drives a sled, a "
    "swing seat and a swivel seat in turn (ride), or lifts a box 15 m away by a physgun (beam). The host's copy must be where "
    "slot 1's is. The host says 'rig: VERDICT ride'. Reds: ride_red. MUTATES the world.")
CFG_ENUM(ride_red, "ride_red", "dev", "off", "off|ride|tool|reach", "VOTVCOOP_RIDE_RED",
    "Red arms of the ride drill: ride, on slot 1, a ridden prop is not claimed; tool, on slot 1, a physgun's hold is not; "
    "reach, on the host, that hold is judged by a hand's reach. Each must say 'rig: VERDICT ride FAIL'.")
