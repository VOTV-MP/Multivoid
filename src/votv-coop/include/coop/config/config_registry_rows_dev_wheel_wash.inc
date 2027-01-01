// coop/config/config_registry_rows_dev_wheel_wash.inc -- the [dev] rows of the wheel wash drill (coop/dev/wheel_wash_drill).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(wheel_wash_drill, "wheel_wash_drill", "dev", false, "VOTVCOOP_WHEEL_WASH_DRILL",
    "Drill (host and slot 1), a wash of a loose ATV wheel (coop/dev/wheel_wash_drill.h): slot 1 washes it with a sponge, then with an "
    "empty hand, which is refused, and the host washes it; then a repair of it, with no toolbox, with one and by the host. Both copies must agree after each. The host says 'rig: VERDICT "
    "wheelwash'. Reds: wheel_wash_red. MUTATES the world.")
CFG_ENUM(wheel_wash_red, "wheel_wash_red", "dev", "off", "off|send|judge|host|fix_send|fix_judge|fix_host", "VOTVCOOP_WHEEL_WASH_RED",
    "Red arms of the wheel wash drill: send, on slot 1, its wash is not asked of the host; judge, on the host, the hand is not "
    "judged; host, on the host, its own wash is not told; fix_send, fix_judge and fix_host, the same of the repair. Each must say 'rig: VERDICT wheelwash FAIL'.")
