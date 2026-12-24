# votv-coop/sources_dev_content.cmake -- the drills and probes of custom content (src/coop/dev/): the pictures, the printer
# models, the measuring and proof runs of what crosses, the content consent button. One per line; sources_dev.cmake includes it.

list(APPEND VOTVCOOP_DEV_SOURCES
    src/coop/dev/picture_drill_line.cpp
    src/coop/dev/content_button_drill.cpp
    src/coop/dev/content_measure.cpp
    src/coop/dev/content_measure_boards.cpp
    src/coop/dev/content_measure_firstdraw.cpp
    src/coop/dev/content_measure_formats.cpp
    src/coop/dev/content_measure_formats_walk.cpp
    src/coop/dev/content_measure_pixels.cpp
    src/coop/dev/content_measure_ready.cpp
    src/coop/dev/content_measure_replay.cpp
    src/coop/dev/content_measure_watch.cpp
    src/coop/dev/content_proof.cpp
    src/coop/dev/content_proof_board.cpp
    src/coop/dev/content_proof_host.cpp
    src/coop/dev/content_proof_host_legs.cpp
    src/coop/dev/content_proof_client.cpp
    src/coop/dev/content_proof_forge.cpp
    src/coop/dev/content_proof_hostile.cpp
    src/coop/dev/content_proof_noise.cpp
    src/coop/dev/content_proof_paper.cpp
    src/coop/dev/content_proof_paper_legs.cpp
    src/coop/dev/content_proof_share.cpp
    src/coop/dev/model_import_fixtures.cpp
    src/coop/dev/model_import_probe.cpp
    src/coop/dev/model_import_probe_cases.cpp
    src/coop/dev/model_import_probe_canon_cases.cpp
    src/coop/dev/printer_model_drill.cpp
    src/coop/dev/printer_model_drill_fixtures.cpp
    src/coop/dev/printer_model_drill_host.cpp
    src/coop/dev/printer_model_drill_client.cpp
    src/coop/dev/printer_model_drill_client_print.cpp
    src/coop/dev/printer_model_drill_client_arms.cpp
    src/coop/dev/printer_model_forge.cpp
    src/coop/dev/picture_drill.cpp
    src/coop/dev/picture_drill_clear.cpp
    src/coop/dev/picture_drill_consent.cpp
    src/coop/dev/picture_drill_client.cpp
    src/coop/dev/picture_drill_fixtures.cpp
    src/coop/dev/picture_drill_host.cpp
    src/coop/dev/picture_drill_hostile.cpp
    src/coop/dev/picture_drill_shown.cpp
    src/coop/dev/picture_drill_twolife.cpp
)
