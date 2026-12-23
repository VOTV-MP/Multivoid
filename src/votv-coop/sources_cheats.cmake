# votv-coop/sources_cheats.cmake -- the cheat tools (src/coop/cheats/, the Tools window of src/ui/ and
# their dispatch), one per line.
#
# Split from sources.cmake when that list passed the 800-line cap. sources.cmake includes this and
# appends VOTVCOOP_CHEATS_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_CHEATS_SOURCES
    src/coop/cheats/cheat_request.cpp
    src/coop/cheats/world_cheats.cpp
    src/coop/cheats/cheat_rights.cpp
    src/coop/cheats/sandbox_gate.cpp
    src/coop/cheats/creature_press.cpp
    src/coop/cheats/menu_click.cpp
    src/coop/cheats/self_teleport.cpp
    src/coop/cheats/cheat_run.cpp
    src/coop/cheats/cheat_told.cpp
    src/coop/cheats/item_catalog.cpp
    src/coop/cheats/item_spawn.cpp
    src/coop/dispatch/event_dispatch_cheat.cpp
    src/ui/event_binds.cpp
    src/ui/host_tools/event_words.cpp
    src/ui/host_tools/spawn_menu_tools.cpp
    src/ui/host_tools/spawn_menu_guest.cpp
    src/ui/host_tools/spawn_menu_strip.cpp
    src/ui/host_tools/host_tools_window.cpp
    src/ui/host_tools/dev_creature_entries.cpp
    src/ui/host_tools/host_tools_creatures.cpp
    src/ui/host_tools/host_tools_developer.cpp
    src/ui/host_tools/host_tools_events.cpp
    src/ui/host_tools/host_tools_event_list.cpp
    src/ui/host_tools/host_tools_event_pane.cpp
    src/ui/host_tools/host_tools_items.cpp
    src/ui/host_tools/host_tools_item_list.cpp
    src/ui/host_tools/host_tools_list_entry.cpp
    src/ui/host_tools/host_tools_myself.cpp
    src/ui/host_tools/host_tools_rows.cpp
    src/ui/host_tools/host_tools_world.cpp
)
