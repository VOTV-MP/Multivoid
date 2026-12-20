// coop/config/config_registry_rows_dev_hint_feed.inc -- the [dev] rows of the hint feed drill (coop/dev/hint_feed_drill): its switch
// and the three reds, one per arm that has one. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hint_feed_drill, "hint_feed_drill", "dev", false, "VOTVCOOP_HINT_FEED_DRILL",
    "Drill, one peer in a world ('rig: VERDICT hint_feed PASS|FAIL|INVALID'): it says lines through the hint feed and reads what "
    "reached the game's own hint feed and the chat. Arms in order: a burst of three joins inside one window must be ONE row "
    "naming all three; with ui.events_as_popups off the same line must land in the chat and no hint be raised; with the game's "
    "own popups setting off the line must land in the chat; five different lines must leave at most three standing and the rest "
    "waiting. It turns the two settings off for its arms and gives them back. FAIL at the first arm that reads otherwise.")
CFG_FLAG(hint_feed_no_coalesce, "hint_feed_no_coalesce", "dev", false, "VOTVCOOP_HINT_FEED_NO_COALESCE",
    "RED of the hint feed drill's burst arm: lines of one kind are not gathered into a row, so three joins are three rows and "
    "the arm must end FAIL. Read once per process. Changes no setting.")
CFG_FLAG(hint_feed_ignore_switch, "hint_feed_ignore_switch", "dev", false, "VOTVCOOP_HINT_FEED_IGNORE_SWITCH",
    "RED of the hint feed drill's switch arm: ui.events_as_popups is not read, so the line goes to the hint feed with the "
    "switch off and the arm must end FAIL. Read once per process. Changes no setting.")
CFG_FLAG(hint_feed_ignore_popups, "hint_feed_ignore_popups", "dev", false, "VOTVCOOP_HINT_FEED_IGNORE_POPUPS",
    "RED of the hint feed drill's popups arm: the game's own popups setting is not read, so the line goes to the hint feed that "
    "the game then drops, and the arm must end FAIL. Read once per process. Changes no setting.")
