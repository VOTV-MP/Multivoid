# votv-coop/sources_dev_creatures.cmake -- the drills and probes of the creatures (src/coop/dev/): the Octa, the kerfurs, the
# wisps, the roach, a creature's hits and what its copies show. One per line. Split from sources_dev.cmake when that
# list passed the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/kerfur_seat_probe.cpp
    src/coop/dev/creature_hit_drill.cpp
    src/coop/dev/octa_drill.cpp
    src/coop/dev/octa_drill_births.cpp
    src/coop/dev/octa_drill_host.cpp
    src/coop/dev/octa_probe.cpp
    src/coop/dev/kerfur_menu_drill.cpp
    src/coop/dev/kerfur_convert_drill.cpp
    src/coop/dev/kerfur_serve_drill.cpp
    src/coop/dev/kerfur_serve_drill_disc.cpp
    src/coop/dev/kerfur_serve_drill_disc_judge.cpp
    src/coop/dev/kerfur_serve_drill_steps.cpp
    src/coop/dev/kerfur_census.cpp
    src/coop/dev/spawn_npc.cpp
    src/coop/dev/wisp_drill.cpp
    src/coop/dev/wisp_drill_guest.cpp
    src/coop/dev/wisp_drill_host.cpp
    src/coop/dev/show_census.cpp
    src/coop/dev/show_census_drill.cpp
    src/coop/dev/erie_drill.cpp
    src/coop/dev/erie_drill_acts.cpp
    src/coop/dev/erie_drill_birth.cpp
    src/coop/dev/erie_drill_client.cpp
    src/coop/dev/erie_drill_host.cpp
    src/coop/dev/erie_drill_measure.cpp
    src/coop/dev/erie_drill_stay.cpp
    src/coop/dev/erie_drill_walk.cpp
    src/coop/dev/erie_drill_world.cpp
    src/coop/dev/drill_creature_stage.cpp
    src/coop/dev/show_drill_judge.cpp
    src/coop/dev/show_drill_host.cpp
    src/coop/dev/show_drill_states.cpp
    src/coop/dev/show_drill_guest.cpp
    src/coop/dev/show_drill_looks.cpp
    src/coop/dev/show_red.cpp
    src/coop/dev/roach_drill.cpp
    src/coop/dev/rows_drill.cpp
    src/coop/dev/rows_drill_follow.cpp
    src/coop/dev/rows_drill_guest.cpp
    src/coop/dev/rows_drill_gunthief.cpp
    src/coop/dev/rows_drill_gunthief_guest.cpp
    src/coop/dev/rows_drill_gunthief_places.cpp
    src/coop/dev/rows_drill_host.cpp
    src/coop/dev/rows_drill_reads.cpp
    src/coop/dev/rows_drill_rob.cpp
)
