# votv-coop/sources_dev_sleep.cmake -- the drill of the eventer's sleep events (src/coop/dev/) and its red arms. One per
# line. Split from sources_dev.cmake at the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/sleep_events_drill.cpp
    src/coop/dev/sleep_events_drill_guest.cpp
    src/coop/dev/sleep_events_drill_wake.cpp
    src/coop/dev/sleep_events_drill_dream.cpp
    src/coop/dev/sleep_events_drill_two.cpp
    src/coop/dev/sleep_events_red.cpp
)
