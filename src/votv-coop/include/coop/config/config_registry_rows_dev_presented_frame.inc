// coop/config/config_registry_rows_dev_presented_frame.inc -- the [dev] row of the present hook's red
// (coop/dev/presented_frame.h). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(presented_frame_red, "presented_frame_red", "dev", false, "VOTVCOOP_PRESENTED_FRAME_RED",
    "Red control of the present hook: a frame reader that is on asks for presented frames and the present is left "
    "unhooked. The run must log 'presented_frame: NO PRESENT SEEN', and a drill that reads a frame counter must end "
    "INVALID. With no reader on it does nothing.")
