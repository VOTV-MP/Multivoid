// coop/config/config_registry_rows_dev_atv_wash.inc -- the [dev] rows of the ATV wash drill (coop/dev/atv_wash_drill).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(atv_wash_drill, "atv_wash_drill", "dev", false, "VOTVCOOP_ATV_WASH_DRILL",
    "Drill (host and slot 1), a wash of an ATV (coop/dev/atv_wash_drill.h): slot 1 washes the host's ATV with a sponge, then with "
    "an empty hand, which is refused, and the host washes the ATV slot 1 drives. Both copies must agree after each. The host says "
    "'rig: VERDICT atvwash'. Reds: atv_wash_red. MUTATES the world.")
CFG_ENUM(atv_wash_red, "atv_wash_red", "dev", "off", "off|send|judge|host", "VOTVCOOP_ATV_WASH_RED",
    "Red arms of the ATV wash drill: send, on slot 1, its wash is not asked of the host; judge, on the host, the hand is not "
    "judged; host, on the host, its own wash is not sent to the driver. Each must say 'rig: VERDICT atvwash FAIL'.")
