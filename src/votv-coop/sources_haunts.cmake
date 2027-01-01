# votv-coop/sources_haunts.cmake -- the strange things on the radio and the far doubles, one per line. Included by sources.cmake,
# whose VOTVCOOP_SOURCES they join.

list(APPEND VOTVCOOP_SOURCES
    src/coop/player/slot_state.cpp
    src/coop/player/far_double.cpp
    src/coop/player/far_double_watch.cpp
    src/coop/dispatch/event_dispatch_far_double.cpp
    src/coop/voice/echo_store.cpp
    src/coop/voice/haunt_sound.cpp
    src/coop/voice/radio_haunt.cpp
    src/coop/voice/radio_peers.cpp
    src/coop/world/rare_roll.cpp
)
