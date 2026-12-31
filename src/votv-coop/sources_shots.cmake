# votv-coop/sources_shots.cmake -- the shot mechanism (src/coop/shots/), its wire family and the RPG lane's two drills, one per line.
#
# sources.cmake includes this and appends VOTVCOOP_SHOTS_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_SHOTS_SOURCES
    src/coop/dev/rpg_guidance_drill.cpp
    src/coop/dev/rpg_hardening_drill.cpp
    src/coop/dispatch/event_dispatch_shots.cpp
    src/coop/shots/rpg_sync.cpp
    src/coop/shots/shot_classes.cpp
    src/coop/shots/shot_copies.cpp
    src/coop/shots/shot_counters.cpp
    src/coop/shots/shot_cue.cpp
    src/coop/shots/shot_effect.cpp
    src/coop/shots/shot_fire_body.cpp
    src/coop/shots/shot_hosted.cpp
    src/coop/shots/shot_judge.cpp
    src/coop/shots/shot_judge_rpg.cpp
    src/coop/shots/shot_outbox.cpp
    src/coop/shots/shot_registry.cpp
    src/coop/shots/shot_ring.cpp
    src/coop/shots/shot_show.cpp
    src/coop/shots/shot_show_rpg.cpp
    src/coop/shots/shot_view.cpp
    src/coop/shots/shot_wire.cpp
    src/coop/shots/viewer_world.cpp
)
