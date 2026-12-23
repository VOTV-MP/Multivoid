// coop/config/config_registry_rows_dev_vidcam.inc -- the [dev] rows of the video camera hint drill and its red.
// Included by config_registry_rows_dev.inc after the disc rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(vidcam_hint_drill, "vidcam_hint_drill", "dev", "off", "off|host|client", "VOTVCOOP_VIDCAM_HINT_DRILL",
    "Drill (the named peer, with drill_cursor=1): once it is in a gameplay world with its player, it puts a video "
    "camera into its hand through the game's own hold step and left-clicks to start a recording; exactly one hint row "
    "must name the player's rotate key (coop/player/vidcam_hint). It opens the camera's screen with that action, clicks "
    "the record button to stop the take and again to start a second one, still one row may stand, and closes the screen "
    "with Escape. Says `rig: VERDICT vidcam-hint PASS` when both held, `FAIL` at a wrong row count, `INVALID` naming "
    "the step the game did not do. Lines tagged [VIDCAM-HINT-DRILL].")
CFG_FLAG(vidcam_hint_red, "vidcam_hint_red", "dev", false, "VOTVCOOP_VIDCAM_HINT_RED",
    "Drill red (with vidcam_hint_drill): the watch on the camera manager's updUI is not registered, so no recording "
    "says how it stops and the drill must say FAIL at the first row count. Off = the watch stands, as designed.")
