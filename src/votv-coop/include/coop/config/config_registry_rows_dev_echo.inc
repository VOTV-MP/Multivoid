// coop/config/config_registry_rows_dev_echo.inc -- the [dev] rows of the echo drill (coop/dev/echo_drill): the switch and the red.
// The speech it plays is noise_drill_wav (config_registry_rows_dev_noise.inc). Both off/empty by default. Included by
// config_registry_rows.inc.
CFG_FLAG(echo_drill, "echo_drill", "dev", false, "VOTVCOOP_ECHO_DRILL",
    "Dev: the echo cancellation drill, on both peers. The capture takes the test tone or a drill's source in a microphone's place, "
    "so no capture device is opened. The host judges the filter, the tap on the game's mix and the wiring between them, and says "
    "`rig: VERDICT echo`.")
CFG_FLAG(echo_wire_off, "echo_wire_off", "dev", false, "VOTVCOOP_ECHO_WIRE_OFF",
    "Dev: the echo drill's red. The capture passes the echo filter by while the filter runs, so the drill starts at its wiring part "
    "and must FAIL there.")
