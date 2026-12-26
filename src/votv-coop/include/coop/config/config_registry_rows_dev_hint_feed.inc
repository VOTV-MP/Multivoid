// coop/config/config_registry_rows_dev_hint_feed.inc -- the [dev] rows of the hint feed drill (coop/dev/hint_feed_drill): its switch
// and its three reds, the switches of the three-player message places drill (coop/dev/message_places_drill), of the two-player
// message colours drill (coop/dev/message_colours_drill) with its red, and of the hint row probe
// (coop/dev/hint_row_probe), and the red of the feed drill's layout arm; the choice red is the a1 drill's skin red too.
// Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hint_feed_drill, "hint_feed_drill", "dev", false, "VOTVCOOP_HINT_FEED_DRILL",
    "Drill, one peer in a world ('rig: VERDICT hint_feed PASS|FAIL|INVALID'): it says lines through the hint feed and reads what "
    "reached the game's own hint feed and the chat. Arms in order: a burst of three joins inside one window must be ONE row "
    "naming all three; with ui.messages.joins set to chat a join line must land in the chat and no hint be raised; with the game's "
    "own popups setting off a line must land in the chat; a line of each kind under each choice of its row must go where the choice "
    "says; five different lines must leave at most three standing and the rest waiting; a row raised while the collapsed hint "
    "panel keeps every layout pass off it must still stand where its width puts it. It changes the ui.messages rows, the "
    "game's popups setting and the panel's visibility for its arms and gives them back. FAIL at the first arm that reads otherwise.")
CFG_FLAG(hint_feed_no_coalesce, "hint_feed_no_coalesce", "dev", false, "VOTVCOOP_HINT_FEED_NO_COALESCE",
    "RED of the hint feed drill's burst arm: lines of one kind are not gathered into a row, so three joins are three rows and "
    "the arm must end FAIL. Read once per process. Changes no setting.")
CFG_FLAG(hint_feed_ignore_choice, "hint_feed_ignore_choice", "dev", false, "VOTVCOOP_HINT_FEED_IGNORE_CHOICE",
    "RED of the hint feed drill's switch and kind arms, and of the a1 drill's skin arm: neither the player's choice nor the "
    "host's rule places a line, so each goes to the hint feed, and the arm must end FAIL at the first line that should have "
    "gone to the chat or been held. Read once per process. Changes no setting.")
CFG_FLAG(hint_feed_ignore_popups, "hint_feed_ignore_popups", "dev", false, "VOTVCOOP_HINT_FEED_IGNORE_POPUPS",
    "RED of the hint feed drill's popups arm: the game's own popups setting is not read, so the line goes to the hint feed that "
    "the game then drops, and the arm must end FAIL. Read once per process. Changes no setting.")
CFG_FLAG(hint_feed_ignore_colours, "hint_feed_ignore_colours", "dev", false, "VOTVCOOP_HINT_FEED_IGNORE_COLOURS",
    "RED of the message colours drill: a line in the chat takes no colour of its kind, so the drill must end FAIL at the first "
    "line it reads in the chat. Read once per process. Changes no setting.")
CFG_FLAG(message_colours_drill, "message_colours_drill", "dev", false, "VOTVCOOP_MESSAGE_COLOURS_DRILL",
    "Drill, a host and one guest on default settings ('rig: VERDICT msgcolours PASS|FAIL|INVALID'): each line goes where its "
    "kind goes by default, in its kind's colour, and an email's subject and a signal's name are in no line. Then the guest "
    "sends every kind to its chat and takes two pictures. The guest's ui.messages rows are given back.")
CFG_FLAG(message_places_drill, "message_places_drill", "dev", false, "VOTVCOOP_MESSAGE_PLACES_DRILL",
    "Drill, three players in one launch (every peer; 'rig: VERDICT msgplace PASS|FAIL|INVALID'): the host's rules and each "
    "player's choices place the message lines, and each peer judges its own tallies. The host sets chat.joins and "
    "chat.player_cheats, A sets ui.messages.host_rest, and each gives its row back. The host also needs "
    "net.allow_player_cheats=yes.")
CFG_FLAG(hint_row_probe, "hint_row_probe", "dev", false, "VOTVCOOP_HINT_ROW_PROBE",
    "Developer: watch every row of the game's hint feed and log where it stands and when its width was read "
    "('hint-row:' lines, a summary a row, a total at the session's end). Changes nothing.")
CFG_FLAG(hint_row_layout_off, "hint_row_layout_off", "dev", false, "VOTVCOOP_HINT_ROW_LAYOUT_OFF",
    "RED of the hint feed drill's layout arm: a new row of the game's hint feed is not laid out before the game reads its "
    "width, and the arm must end FAIL. Read once per process. Changes no setting.")
