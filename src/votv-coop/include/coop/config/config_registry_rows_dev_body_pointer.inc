// coop/config/config_registry_rows_dev_body_pointer.inc -- the [dev] rows of the body pointer drill (coop/dev/body_pointer_drill).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(body_pointer_drill, "body_pointer_drill", "dev", "off", "off|pair|late", "VOTVCOOP_BODY_POINTER_DRILL",
    "Drill (host), another player's body stops no click on a screen (coop/dev/body_pointer_drill.h): pair, with slot 1 before the "
    "base computer; late, then slot 2's body made while the host is in the screen. The host says 'rig: VERDICT bodyclick'. Reds: "
    "body_pointer_red. Moves slot 1.")
CFG_ENUM(body_pointer_red, "body_pointer_red", "dev", "off", "off|stay|keep|late", "VOTVCOOP_BODY_POINTER_RED",
    "Red arms of the body pointer drill, on the host: stay, the bodies go on stopping the pointer in a screen; keep, they let it "
    "through after the screen too; late, a body made meanwhile stops it. Each must say 'rig: VERDICT bodyclick FAIL'.")
