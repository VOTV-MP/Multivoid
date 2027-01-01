// coop/config/config_registry_rows_dev_light_string.inc -- the [dev] rows of the drill of the hung strings of lights
// (coop/dev/light_string_drill.h) and of the lane's red arms (coop/world/light_string_rules.h). Included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(light_string_red, "light_string_red", "dev", "off", "off|silent|held|reach|step|share|key|pending|budget|keep|drain",
    "VOTVCOOP_LIGHT_STRING_RED",
    "Developer red arms of the hung strings of lights: never set. silent: what a player hangs or takes stays on that machine. "
    "held, reach, step, share, key, budget: the host drops that rule for a guest's ask. pending: a guest gets an item for any "
    "gone that names it. keep: the host leaves a string past the wire out of a joiner's set. drain: a string built earlier in "
    "the same frame is not looked for.")
CFG_ENUM(light_string_drill, "light_string_drill", "dev", "off", "off|on|alone", "VOTVCOOP_LIGHT_STRING_DRILL",
    "Drill of the hung strings of lights (`rig: VERDICT lightstring`). on: the host and client 1, client 1 launched late and "
    "rejoined once (VOTVCOOP_CAN_DIR). alone: the host with nobody. It MUTATES the world.")
