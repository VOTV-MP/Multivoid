# votv-coop/sources_dev_props.cmake -- the drills of the props' and the lockers' lanes (src/coop/dev/), one per line. Included by
# sources_dev.cmake, whose VOTVCOOP_DEV_SOURCES they join.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/charger_drill.cpp
    src/coop/dev/charger_drill_guest.cpp
    src/coop/dev/charger_drill_host.cpp
    src/coop/dev/charger_drill_world.cpp
    src/coop/dev/locker_contents_drill.cpp
)
