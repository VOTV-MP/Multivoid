# votv-coop/sources_saves.cmake -- the DLL's units that hold a hosted save and back the saves up, one
# per line, with the profile store's selftest.

list(APPEND VOTVCOOP_SOURCES
    src/coop/save/slot_lock.cpp
    src/coop/player/player_profile_store_selftest.cpp
    src/coop/save/save_guard.cpp
    src/coop/save/save_guard_selftest.cpp
    src/harness/host_slot_gate.cpp
)
