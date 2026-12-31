# votv-coop/sources_dev_classes.cmake -- the drills and probes of the game's loaded classes and the object index (src/coop/dev/).
# One per line. Split from sources_dev.cmake when that list stood at the 800-line cap; it includes this one.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/class_index_parity.cpp
    src/coop/dev/class_lifetime_probe.cpp
    src/coop/dev/class_load_probe.cpp
    src/coop/dev/class_ready_drill.cpp
    src/coop/dev/class_trip_census.cpp
    src/coop/dev/drill_class_pick.cpp
    src/coop/dev/object_index_probe.cpp
    src/coop/dev/slot_reuse_drill.cpp
)
