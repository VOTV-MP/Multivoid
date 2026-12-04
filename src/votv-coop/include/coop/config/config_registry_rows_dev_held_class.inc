// coop/config/config_registry_rows_dev_held_class.inc -- the [dev] row of the held-subclass arms: the one red arm of the
// explosion drill's request_rocket_rapid, the flood drill's mend_tape and the ATV drill's tape_repair. Included by
// config_registry_rows_dev.inc after the hand record rows. The entry forms are config_registry_rows.inc's.

CFG_FLAG(held_class_exact, "held_class_exact", "dev", false, "VOTVCOOP_HELD_CLASS_EXACT",
    "Developer red arm of the held-subclass arms (explosion_drill=request_rocket_rapid, flood_drill=mend_tape, "
    "atv_gate_drill=tape_repair): set on the HOST, never in play. The host's judges of a client's rocket shot, pipe "
    "repair and ATV repair ask the hand for the exact class (prop_funGun_rpg_C, prop_toolbox_C), as they did before a "
    "subclass counted: the rapid launcher's shot is refused as 'gun not held', and the duct tape's repair as 'no toolbox in "
    "the hand' and 'no_item'. Each arm must say FAIL at its first refusal.")
