# votv-coop/sources_dev_props.cmake -- the drills of the props' and the lockers' lanes and of the sounds (src/coop/dev/), one per line. Included by
# sources_dev.cmake, whose VOTVCOOP_DEV_SOURCES they join.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/ask_stuck_drill.cpp
    src/coop/dev/ask_stuck_drill_again.cpp
    src/coop/dev/ask_stuck_drill_guest.cpp
    src/coop/dev/ask_stuck_drill_host.cpp
    src/coop/dev/ask_stuck_drill_take.cpp
    src/coop/dev/ask_stuck_drill_world.cpp
    src/coop/dev/break_blast_drill.cpp
    src/coop/dev/chair_drill.cpp
    src/coop/dev/charger_drill.cpp
    src/coop/dev/charger_drill_guest.cpp
    src/coop/dev/charger_drill_host.cpp
    src/coop/dev/charger_drill_world.cpp
    src/coop/dev/child_release_drill.cpp
    src/coop/dev/disc_take_drill.cpp
    src/coop/dev/deck_row_drill.cpp
    src/coop/dev/placed_end_drill.cpp
    src/coop/dev/poo_drill.cpp
    src/coop/dev/floppy_fill_drill.cpp
    src/coop/dev/jointed_damage_drill.cpp
    src/coop/dev/open_container_drill.cpp
    src/coop/dev/guest_act_sound_drill.cpp
    src/coop/dev/sound_drill.cpp
    src/coop/dev/sound_drill_acts.cpp
    src/coop/dev/locker_contents_drill.cpp
)
