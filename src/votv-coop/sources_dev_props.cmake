# votv-coop/sources_dev_props.cmake -- the drills of the props' and the lockers' lanes and of the sounds (src/coop/dev/), one per line. Included by
# sources_dev.cmake, whose VOTVCOOP_DEV_SOURCES they join.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/ask_stuck_drill.cpp
    src/coop/dev/ask_stuck_drill_again.cpp
    src/coop/dev/ask_stuck_drill_guest.cpp
    src/coop/dev/ask_stuck_drill_host.cpp
    src/coop/dev/ask_stuck_drill_pause.cpp
    src/coop/dev/ask_stuck_drill_pause_guest.cpp
    src/coop/dev/ask_stuck_drill_seed.cpp
    src/coop/dev/ask_stuck_drill_seed_guest.cpp
    src/coop/dev/ask_stuck_drill_take.cpp
    src/coop/dev/ask_stuck_drill_world.cpp
    src/coop/dev/break_blast_drill.cpp
    src/coop/dev/chair_drill.cpp
    src/coop/dev/atm_drill.cpp
    src/coop/dev/award_drill.cpp
    src/coop/dev/charger_drill.cpp
    src/coop/dev/charger_drill_guest.cpp
    src/coop/dev/charger_drill_host.cpp
    src/coop/dev/charger_drill_world.cpp
    src/coop/dev/child_release_drill.cpp
    src/coop/dev/disc_take_drill.cpp
    src/coop/dev/deck_row_drill.cpp
    src/coop/dev/placed_end_drill.cpp
    src/coop/dev/soap_drill.cpp
    src/coop/dev/poo_drill.cpp
    src/coop/dev/floppy_fill_drill.cpp
    src/coop/dev/jointed_damage_drill.cpp
    src/coop/dev/own_health_drill.cpp
    src/coop/dev/mic_toy_drill.cpp
    src/coop/dev/open_container_drill.cpp
    src/coop/dev/guest_act_sound_drill.cpp
    src/coop/dev/sound_drill.cpp
    src/coop/dev/sound_drill_acts.cpp
# votv-coop/sources_dev_props.cmake -- the drills of the ported prop_act families and of single props (src/coop/dev/). One per
# line. Split from sources_dev.cmake at the 800-line cap; it includes this one.
    src/coop/dev/prop_act_port_drill.cpp
    src/coop/dev/prop_act_port_drill_host.cpp
    src/coop/dev/prop_act_port_drill_peers.cpp
    src/coop/dev/prop_act_port_drill_consume.cpp
    src/coop/dev/prop_act_port_drill_kitchen.cpp
    src/coop/dev/prop_act_port_drill_stock.cpp
    src/coop/dev/prop_act_port_drill_usedon.cpp
    src/coop/dev/prop_act_port_drill_hostact.cpp
    src/coop/dev/prop_act_port_drill_gadget.cpp
    src/coop/dev/prop_act_port_drill_touch.cpp
    src/coop/dev/prop_act_port_drill_self.cpp
    src/coop/dev/prop_act_port_drill_curio.cpp
    src/coop/dev/prop_act_port_drill_critter.cpp
    src/coop/dev/bucket_fill_drill.cpp
    src/coop/dev/atv_wash_drill.cpp
    src/coop/dev/wheel_wash_drill.cpp
    src/coop/dev/fixture_wash_drill.cpp
    src/coop/dev/notebook_drill_drop.cpp
    src/coop/dev/pile_twin_drill.cpp
    src/coop/dev/row_pen_hold.cpp
    src/coop/dev/snowman_drill.cpp
    src/coop/dev/ride_drill.cpp
    src/coop/dev/wire_drill.cpp
    src/coop/dev/velocity_stick_drill.cpp
    src/coop/dev/garbage_gun_drill.cpp
    src/coop/dev/hand_tool_drill.cpp
    src/coop/dev/locker_contents_drill.cpp
)
