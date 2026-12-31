# votv-coop/sources_laptop.cmake -- the base's computer and the portable PC (src/coop/interactables/), one per line.
#
# sources.cmake includes this and appends VOTVCOOP_LAPTOP_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_LAPTOP_SOURCES
    src/coop/interactables/laptop_tab.cpp
    src/coop/interactables/laptop_camera.cpp
    src/coop/interactables/laptop_camera_words.cpp
    src/coop/interactables/laptop_camera_host.cpp
    src/coop/interactables/laptop_camera_client.cpp
    src/coop/interactables/laptop_power.cpp
    src/coop/interactables/laptop_power_intent.cpp
    src/coop/interactables/laptop_parts_reset.cpp
    src/coop/interactables/portable_pc_lid.cpp
    src/coop/interactables/laptop_buffer_sync.cpp
)
