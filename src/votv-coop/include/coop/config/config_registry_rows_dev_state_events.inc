// coop/config/config_registry_rows_dev_state_events.inc -- the [dev] row of the drill of the balance, the base alarm and
// the drive slots told by the game's own events. Included by config_registry_rows_dev_siblings.inc, so the row keeps its
// place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(state_events_drill, "state_events_drill", "dev", "off",
    "off|green|balance_red|alarm_red|drive_red",
    "VOTVCOOP_STATE_EVENTS_DRILL",
    "Drill (the HOST and the client, the same value): the balance, the base alarm and the drive slots are told by the "
    "game's own events. The verdict is 'rig: VERDICT state-events PASS|FAIL|INVALID'; a bound passing says INVALID. "
    "green: the host adds points, flips the alarm and back, seats a drive in a free slot and pulls it out, the client's "
    "copy following each; then the client runs its alarm off and on, and the host's trigger follows. "
    "balance_red, alarm_red, drive_red (developer red arms, never set otherwise): the named lane keeps no mark of the "
    "change, so the run must say FAIL at that lane's step.")
