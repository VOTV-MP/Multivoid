# votv-coop/sources_dev_world.cmake -- the drills of the world's own events and things (src/coop/dev/).
# One per line. Split from sources_dev.cmake when that list stood near the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/chamber_drill.cpp
    src/coop/dev/own_roll_drill.cpp
    src/coop/dev/own_roll_drill_guest.cpp
    src/coop/dev/own_roll_drill_rows.cpp
    src/coop/dev/own_roll_drill_world.cpp
    src/coop/dev/virus_drill.cpp
    src/coop/dev/virus_drill_run.cpp
    src/coop/dev/story_drill.cpp
    src/coop/dev/story_drill_events.cpp
    src/coop/dev/story_drill_ship.cpp
    src/coop/dev/story_drill_halloween.cpp
    src/coop/dev/easter_drill.cpp
    src/coop/dev/easter_drill_talk.cpp
    src/coop/dev/easter_drill_angry.cpp
)
