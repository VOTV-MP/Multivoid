# sources_dev_comms.cmake -- the developer drills of the walkie-talkies' features, split off sources_dev.cmake,
# included by sources.cmake.
list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/far_double_drill.cpp
    src/coop/dev/radio_haunt_drill.cpp
    src/coop/dev/signal_module_drill.cpp
    src/coop/dev/walkie_away_drill.cpp
    src/coop/dev/walkie_battery_drill.cpp
    src/coop/dev/walkie_drill.cpp
    src/coop/dev/walkie_pair_drill.cpp
)
