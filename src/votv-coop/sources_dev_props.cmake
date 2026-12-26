# votv-coop/sources_dev_props.cmake -- the drills of the ported prop_act families and of single props (src/coop/dev/). One per
# line. Split from sources_dev.cmake at the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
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
)
