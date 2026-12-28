// coop/config/config_registry_rows_dev_float.inc -- the [dev] rows of the Ariral float's drill (coop/dev/float_drill).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(float_drill, "float_drill", "dev", "off", "off|live|join", "VOTVCOOP_FLOAT_DRILL",
    "Drill (host and slot 1), the Ariral float (coop/dev/float_drill.h): the host runs the event with slot 1 in the world "
    "(live) or before it is in (join). Slot 1 must hold the floating props where the host's are and see the show, then hold "
    "them where they came to rest with the show over. The host says 'rig: VERDICT float'. Reds: float_red. MUTATES the world.")
CFG_ENUM(float_red, "float_red", "dev", "off", "off|props|settle|show|join", "VOTVCOOP_FLOAT_RED",
    "Red arms of the float drill, on the host: props, a lifted prop is not streamed; settle, a dropped one is streamed for as long as its body is awake; show, the show's cues are not sent; "
    "join, a joiner is not told of the show. Each must say 'rig: VERDICT float FAIL'.")
