# votv-coop/sources_player_data.cmake -- the DLL's units that move the players' saved data into the
# player data folder and hold a hosted save, one per line. The folder's own unit is in the net library's
# list (sources.cmake), since the identity waits for it.

list(APPEND VOTVCOOP_SOURCES
    src/coop/player_data/slot_lock.cpp
    src/coop/player_data/slot_move.cpp
    src/coop/player_data/slot_pass.cpp
    src/coop/player_data/slot_pass_selftest.cpp
    src/harness/host_slot_gate.cpp
)
