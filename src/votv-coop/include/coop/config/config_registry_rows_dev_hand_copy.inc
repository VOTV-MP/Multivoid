// coop/config/config_registry_rows_dev_hand_copy.inc -- the [dev] rows of the hand mirror held as the game holds its item
// (coop/player/hand_item::HoldCopy). Included by config_registry_rows_dev_siblings.inc; the entry forms are
// config_registry_rows.inc's.

CFG_FLAG(hand_copy_as_before, "hand_copy_as_before", "dev", false, "VOTVCOOP_HAND_COPY_AS_BEFORE",
    "Developer red arm (BOTH peers): another player's held item is built as before it was held as the game holds it -- a "
    "display only, not attached, listed by a world save, and built again each time it destroys itself. A held Erie then "
    "spawns live ones without end.")
CFG_FLAG(hand_copy_loose, "hand_copy_loose", "dev", false, "VOTVCOOP_HAND_COPY_LOOSE",
    "Developer red arm (BOTH peers): the copy of another player's held item is not attached to their body, everything "
    "else in place. A held Erie's copy then spawns one live one, destroys itself and is not built again.")
