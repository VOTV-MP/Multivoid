// coop/config/config_registry_rows_dev_pause_players.inc -- the [dev] row of the Players page drill and its red arms
// (coop/dev/pause_players_drill.h). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(pause_players_drill, "pause_players_drill", "dev", "off", "off|open|open_red|perf|perf_red|stale|stale_red|armtwice|armtwice_red|armtwice_crem|armtwice_crem_red|armkeep|armkeep_red|reconcile|reconcile_red|resume|resume_red|joinleave|joinleave_red|clipboard|clipboard_red|listed|listed_red|highlight|highlight_red|ownmic|ownmic_red|restore|restore_red|volume|volume_red|valuebox|valuebox_red|perm|perm_red|sessionend|sessionend_red|identity|identity_red|right|right_red|look", "VOTVCOOP_PAUSE_PLAYERS_DRILL",
    "Drill of the pause menu's Players page, in a session, with drill_cursor on and "
    "menu_autoload into a fresh world: it opens the pause menu as the player does, presses the Players button and the page's "
    "buttons with posted mouse messages and judges each arm on the event it names. Verdict lines `rig: VERDICT "
    "pause-players-<arm> PASS|FAIL|INVALID`. 'open': enterPause fired once, the page built with every delegate bound, the "
    "pause menu's resume closed it (one resume). 'perf': 100 synthetic rows, at most ten card widgets live, then the "
    "apply and scroll cost over 3000 samples that changed something, against 250 us and 1000 us at p99. 'stale': a card is picked, the list scrolled, Kick pressed: the host's reply "
    "names the picked player. 'armtwice': the first Ban press arms, survives a ping change of the row and the host answers nothing, the second acts; "
    "'armtwice_crem' the same for the crematorium; 'armkeep' is armtwice's script, its red drops the arm at the ping change. "
    "'reconcile': Players, the game's Settings, its Back, Players shows the page. 'resume': the pause menu's resume with the page up "
    "runs the close work and the next open starts clean. 'joinleave': synthetic rows joining and leaving move the count line and "
    "the pick. 'clipboard': Copy of a stored test code is read back from the clipboard with the history and cloud "
    "exclusions present, the 60 s clear empties it, and a clipboard changed meanwhile is left alone. 'listed': the toggle "
    "hides and re-lists the game. 'highlight': at each of 20 changes of Help & Info's label colour after the pause menu opens, the Players label and the button tint equal Help & Info's, read in the same call as the change; the verdict line prints all four values. 'ownmic' (with voice.test_tone=1): on the player's own row the mute check mutes and unmutes the microphone, and with no microphone the card and the hint feed say so. The arms above run on the "
    "host (`rig: READY hosting`). Two peers run the rest, each reading the same value, and the lobby chat sequences them: "
    "'restore' (the host presses Restore on the client's row, the client's receiver refills its vitals, read at that apply), "
    "'volume' (client: a drag sets the host's volume, a rebind never writes, Mute sets 0 and back, the card says 'muted for you' "
    "and the row's value box stays collapsed; 'valuebox' is its script with a red that leaves the box as the game's row shows it), 'perm' (client: a Teleport grant made mid-session shows "
    "the action buttons at the bits event; the host grants and takes it back on every end), 'sessionend' (client: the "
    "host's loss collapses the button, hands the switcher back and clears the code; the rig's --rehost kills the host) and "
    "'identity' (client: the second life in one process drops the old menu and its rows resolve; --rehost again) and 'look' (client: the host's row picked, a shot of the window in coop-screenshots; a measurement, not a judge). "
    "'right' (the host picks the client's card and presses the row for one player's Sandbox menu and cheats three times, judging "
    "that the client's entry reads Allowed, then Not allowed, then unset and the button says each; its red makes the press write "
    "nothing). The "
    "client's arms start at `rig: READY joined`. Each '<arm>_red' "
    "(developer red arm, never set) switches off the one production path that arm tests and expects FAIL: the pool "
    "keeps a card per row, the band resolves by the window's first row, one Ban press acts, the reconcile is skipped, "
    "the resume hook is skipped, a join does not re-rank, Copy writes nothing, the toggle writes nothing, the tint is "
    "not copied, the own card leaves the missing microphone out, the client's receiver skips the refill, a ping change drops an armed button, the crematorium's first press acts, the volume row's value box is left as the game's row shows it, a rebind writes the volume, the page's bits observer is skipped, the "
    "session end skips the hand-back, the menu drops are skipped. Writes nothing.")
