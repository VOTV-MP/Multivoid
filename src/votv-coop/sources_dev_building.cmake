# votv-coop/sources_dev_building.cmake -- the drills of the building pieces (src/coop/dev/): walls, nails, posters and rugs.
# One per line. Split from sources_dev.cmake when that list stood at the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/building_nail_selftest.cpp
    src/coop/dev/building_join_drill.cpp
    src/coop/dev/building_state_drill.cpp
    src/coop/dev/building_state_drill_host.cpp
    src/coop/dev/building_state_drill_client.cpp
    src/coop/dev/building_state_drill_hit_host.cpp
    src/coop/dev/building_state_drill_hit_client.cpp
    src/coop/dev/building_state_drill_h8.cpp
    src/coop/dev/building_state_drill_nail_acts.cpp
    src/coop/dev/building_state_drill_nail_client.cpp
    src/coop/dev/building_state_drill_nail_host.cpp
    src/coop/dev/building_state_drill_nail_hit_host.cpp
    src/coop/dev/building_state_drill_rug_host.cpp
    src/coop/dev/building_state_drill_rug_client.cpp
    src/coop/dev/building_state_drill_rug_alone.cpp
    src/coop/dev/build_place_drill.cpp
    src/coop/dev/build_place_drill_guest.cpp
    src/coop/dev/roll_drill.cpp
    src/coop/dev/roll_drill_world.cpp
    src/coop/dev/roll_drill_guest.cpp
    src/coop/dev/roll_drill_guest_aim.cpp
    src/coop/dev/roll_drill_host.cpp
    src/coop/dev/roll_drill_legs.cpp
    src/coop/dev/roll_drill_legs_more.cpp
    src/coop/dev/roll_drill_forged.cpp
    src/coop/dev/roll_drill_candle.cpp
    src/coop/dev/roll_drill_faucet.cpp
)
