# votv-coop/sources_player_data.cmake -- the DLL's units that settle the player data folder, move the
# players' saved data into it, hold a hosted save and back the saves up, one per line. The folder's own
# unit is in the net library's list (sources_net.cmake), since the identity reads it; the profile store's
# selftest of the same files stands here too.

list(APPEND VOTVCOOP_SOURCES
    src/coop/player_data/adoption_selftest.cpp
    src/coop/player_data/folder_settle.cpp
    src/coop/player_data/slot_lock.cpp
    src/coop/player_data/slot_move.cpp
    src/coop/player_data/slot_pass.cpp
    src/coop/player_data/slot_pass_selftest.cpp
    src/coop/player/player_profile_store_selftest.cpp
    src/coop/save/save_guard.cpp
    src/coop/save/save_guard_selftest.cpp
    src/harness/host_slot_gate.cpp
)
