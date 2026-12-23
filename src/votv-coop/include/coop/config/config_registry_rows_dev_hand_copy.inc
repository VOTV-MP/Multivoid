// coop/config/config_registry_rows_dev_hand_copy.inc -- the [dev] rows of the hand mirror held as the game holds its item
// (coop/player/hand_item::HoldCopy): its drill (coop/dev/hand_copy_drill) and its red arms. Included by
// config_registry_rows_dev_siblings.inc; the entry forms are config_registry_rows.inc's.

CFG_FLAG(hand_copy_drill, "hand_copy_drill", "dev", false, "VOTVCOOP_HAND_COPY_DRILL",
    "Drill (BOTH peers; the host says the verdict `rig: VERDICT handcopy`): the copy of a held Erie in another player's "
    "hand stands, attached to their body, with no live Erie: the client holds it and the host judges, the host's world "
    "gather then lists neither the copy nor an Erie, the host holds it and the client judges, and the client joins again "
    "while the host holds it (the rig's --rejoin on `handcopy: REJOIN`, with --rejoin-env VOTVCOOP_HAND_COPY_REJOIN=1). "
    "The reds are hand_copy_as_before and hand_copy_loose.")

CFG_FLAG(hand_copy_as_before, "hand_copy_as_before", "dev", false, "VOTVCOOP_HAND_COPY_AS_BEFORE",
    "Developer red arm (BOTH peers): another player's held item is built as before it was held as the game holds it -- a "
    "display only, not attached, listed by a world save, and built again each time it destroys itself. A held Erie then "
    "spawns live ones without end.")
CFG_FLAG(hand_copy_loose, "hand_copy_loose", "dev", false, "VOTVCOOP_HAND_COPY_LOOSE",
    "Developer red arm (BOTH peers): the copy of another player's held item is not attached to their body, everything "
    "else in place. A held Erie's copy then spawns one live one, destroys itself and is not built again.")
