# votv-coop/sources_saves.cmake -- the DLL's units that hold a hosted save and back the saves up, one
# per line, with the save a live world stands in, a stored set's record and what a save could not write of
# it, and the profile store's selftest.

list(APPEND VOTVCOOP_SOURCES
    src/coop/save/slot_lock.cpp
    src/coop/save/world_lineage.cpp
    src/coop/player/player_profile_record.cpp
    src/coop/player/player_profile_owed.cpp
    src/coop/player/player_profile_world.cpp
    src/coop/player/player_profile_store_selftest.cpp
    src/coop/player/player_profile_world_selftest.cpp
    src/coop/save/save_guard.cpp
    src/coop/save/save_guard_selftest.cpp
    src/harness/host_slot_gate.cpp
)
