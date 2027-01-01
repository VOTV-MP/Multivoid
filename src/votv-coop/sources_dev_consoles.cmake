# votv-coop/sources_dev_consoles.cmake -- the drills of the desk, the SAT consoles, the laptop and the servers (src/coop/dev/), one
# per line. Included by sources_dev.cmake, whose VOTVCOOP_DEV_SOURCES they join.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/console_drill.cpp
    src/coop/dev/console_drill_alert.cpp
    src/coop/dev/console_drill_box.cpp
    src/coop/dev/console_drill_print.cpp
    src/coop/dev/desk_blast_drill.cpp
    src/coop/dev/desk_blast_drill_guest.cpp
    src/coop/dev/desk_crossing_drill.cpp
    src/coop/dev/desk_dial_drill.cpp
    src/coop/dev/desk_ping_drill.cpp
    src/coop/dev/desk_ping_drill_observer.cpp
    src/coop/dev/desk_stand.cpp
    src/coop/dev/desk_verb_drill.cpp
    src/coop/dev/desk_verb_drill_desk.cpp
    src/coop/dev/desk_verb_drill_refiner.cpp
    src/coop/dev/dish_server_drill.cpp
    src/coop/dev/dish_server_drill_alone.cpp
    src/coop/dev/dish_server_drill_buttons.cpp
    src/coop/dev/dish_server_drill_repair.cpp
    src/coop/dev/dish_server_drill_repair_guest.cpp
    src/coop/dev/dish_server_drill_stage.cpp
    src/coop/dev/dish_server_drill_table.cpp
    src/coop/dev/drill_reds.cpp
    src/coop/dev/gray_box_drill.cpp
    src/coop/dev/laptop_camera_drill.cpp
    src/coop/dev/laptop_camera_drill_guest.cpp
    src/coop/dev/laptop_camera_drill_steps.cpp
    src/coop/dev/laptop_camera_drill_world.cpp
    src/coop/dev/laptop_drill.cpp
    src/coop/dev/laptop_power_drill.cpp
    src/coop/dev/laptop_power_drill_arms.cpp
    src/coop/dev/laptop_power_drill_client.cpp
    src/coop/dev/laptop_power_drill_host.cpp
    src/coop/dev/laptop_tab_drill.cpp
    src/coop/dev/laptop_tab_drill_steps.cpp
    src/coop/dev/physmods_drill.cpp
    src/coop/dev/physmods_drill_guest.cpp
    src/coop/dev/physmods_drill_world.cpp
    src/coop/dev/sat_console_drill.cpp
    src/coop/dev/sat_console_drill_holds.cpp
    src/coop/dev/server_drill.cpp
    src/coop/dev/server_upgrade_drill.cpp
)
