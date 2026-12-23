// coop/config/config_registry_rows_dev_content_button.inc -- the [dev] row of the Players page's Custom content button drill
// (coop/dev/content_button_drill.h). Included by config_registry_rows_dev_siblings.inc, so the row keeps its place in every
// expansion of the list. The entry form is config_registry_rows.inc's.

CFG_ENUM(content_button_drill, "content_button_drill", "dev", "off", "off|on|red_always", "VOTVCOOP_CONTENT_BUTTON_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT content-button PASS|FAIL|INVALID') of the Players page's Custom content button. The host "
    "paints a frame it spawns with the picture drill's picture files, so it needs rig_asset_folder and starts with "
    "new_game_rules=customContent=1; the client's content.custom is 'ask'. The host's Players page has no button; the client "
    "answers the offer Not now, finds the button, presses it (the offer opens with Back at the left) and closes it by a posted "
    "Escape with the answer still No. Opens the pause menu on both peers. red_always (never set otherwise): the button shows "
    "with nothing to reopen, so the drill must FAIL on the host's page.")
