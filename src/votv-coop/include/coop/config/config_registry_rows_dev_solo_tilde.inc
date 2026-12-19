// coop/config/config_registry_rows_dev_solo_tilde.inc -- the [dev] rows of the solo tilde drill (coop/dev/solo_tilde_drill.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_direct_password.inc is, so the rows keep their place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(solo_tilde_drill, "solo_tilde_drill", "dev", false, "VOTVCOOP_SOLO_TILDE_DRILL",
    "Drill, on one peer that loaded a world with no session (menu_autoload, `rig: READY solo-world`): once the overlay is up, "
    "posts one tilde press to the game window and judges that the overlay's window procedure passed it on to the game (its "
    "own count of the press: met, and kept or not). What the game then does with the key is not measured, since a key posted "
    "into a window nobody has focused does not reliably reach the game's input; the console opening is proven by hands-on. "
    "Says `rig: VERDICT solo-tilde PASS` then, FAIL when the overlay kept the key from the game, INVALID when the overlay "
    "never came up or the press never arrived. The overlay's foreground test is waived while this is on, since the drill's "
    "window is nobody's focus, so the session test is what it measures. Writes nothing.")
CFG_FLAG(solo_tilde_red, "solo_tilde_red", "dev", false, "VOTVCOOP_SOLO_TILDE_RED",
    "The solo tilde drill's red arm (developer red arm, never set): the overlay takes the tilde key with no session test, as "
    "it did before, so the key never reaches the game and the drill says FAIL.")
