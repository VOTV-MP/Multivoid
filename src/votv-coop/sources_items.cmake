# votv-coop/sources_items.cmake -- the items lanes (src/coop/items/), one per line.
#
# Split from sources.cmake when that list neared the 800-line cap. sources.cmake includes this and
# appends VOTVCOOP_ITEMS_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_ITEMS_SOURCES
    src/coop/items/hook_sync.cpp
    src/coop/items/hook_anchor.cpp
    src/coop/items/hook_retrieve.cpp
    src/coop/items/hook_prop_claim.cpp
    src/coop/items/hook_constraint.cpp
    src/coop/items/broom_stroke.cpp
    src/coop/items/broom_push.cpp
    src/coop/items/coingun_sync.cpp
    src/coop/items/coingun_arbiter.cpp
    src/coop/items/coingun_collect.cpp
    src/coop/items/atm_intent.cpp
    src/coop/items/point_sack_intent.cpp
    src/coop/items/order_sync.cpp
    src/coop/items/order_queue_sync.cpp
    src/coop/items/inventory_pickup_sync.cpp
    src/coop/items/player_inventory_sync.cpp
    src/coop/items/player_profile_convert.cpp
    src/coop/items/player_profile_notices.cpp
    src/coop/items/player_profile_stream.cpp
    src/coop/items/item_contents.cpp
    src/coop/items/item_contents_classes.cpp
    src/coop/items/item_contents_seams.cpp
    src/coop/items/money_counts.cpp
    src/coop/items/money_counts_table.cpp
    src/coop/items/money_counts_seams.cpp
    src/coop/items/money_counts_selftest.cpp
    src/coop/items/inventory_wire.cpp
    src/coop/items/inventory_wire_selftest.cpp
    src/coop/items/save_record_wire.cpp
    src/coop/items/hotbar_icon_edge.cpp
)
