# votv-coop/sources_object_content.cmake -- the object-content lane (src/coop/object_content/): the lane, its formats and its kinds, one per line.
#
# Split from sources.cmake when that list passed the 800-line cap. sources.cmake includes this and
# appends VOTVCOOP_OBJECT_CONTENT_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_OBJECT_CONTENT_SOURCES
    src/coop/object_content/content.cpp
    src/coop/object_content/content_adapter.cpp
    src/coop/object_content/content_budget.cpp
    src/coop/object_content/content_dev.cpp
    src/coop/object_content/content_selftest.cpp
    src/coop/object_content/content_join.cpp
    src/coop/object_content/content_send.cpp
    src/coop/object_content/content_sink.cpp
    src/coop/object_content/content_state.cpp
    src/coop/object_content/formats/jpeg.cpp
    src/coop/object_content/formats/png.cpp
    src/coop/object_content/formats/png_decode.cpp
    src/coop/object_content/kinds/custom_picture.cpp
    src/coop/object_content/kinds/custom_picture_cache.cpp
    src/coop/object_content/kinds/custom_picture_dev.cpp
    src/coop/object_content/kinds/custom_picture_forge.cpp
    src/coop/object_content/kinds/custom_picture_gate.cpp
    src/coop/object_content/kinds/custom_picture_host.cpp
    src/coop/object_content/kinds/custom_picture_names.cpp
    src/coop/object_content/kinds/custom_picture_rows.cpp
    src/coop/object_content/kinds/custom_picture_store.cpp
    src/coop/object_content/kinds/custom_picture_uses.cpp
    src/coop/object_content/kinds/custom_picture_want.cpp
    src/coop/object_content/kinds/paper_drawable.cpp
    src/coop/object_content/kinds/paper_drawable_index.cpp
    src/coop/object_content/kinds/paper_drawable_lane.cpp
    src/coop/object_content/kinds/paper_drawable_reach.cpp
    src/coop/object_content/kinds/whiteboard.cpp
    src/coop/object_content/kinds/whiteboard_index.cpp
    src/coop/object_content/kinds/whiteboard_lane.cpp
    src/coop/object_content/kinds/whiteboard_reach.cpp
    src/coop/object_content/kinds/window_grime.cpp
)
