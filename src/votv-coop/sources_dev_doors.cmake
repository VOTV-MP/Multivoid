# votv-coop/sources_dev_doors.cmake -- the drills of a door or a lid a player drags (src/coop/dev/): what it shows.
# One per line. Split from sources_dev.cmake when that list stood at the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/swinger_drill.cpp
    src/coop/dev/swinger_drill_join.cpp
    src/coop/dev/swinger_drill_pose.cpp
    src/coop/dev/swinger_feed.cpp
    src/coop/dev/two_hands_drill.cpp
    src/coop/dev/two_hands_drill_host.cpp
)
