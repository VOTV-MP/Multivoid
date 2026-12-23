// coop/config/config_registry_rows_dev_native_dialog.inc -- the [dev] row of the native dialog drill (coop/dev/native_dialog_drill.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_solo_tilde.inc is, so the row keeps its place in every
// expansion of the list. The entry form is config_registry_rows.inc's.

CFG_ENUM(native_dialog_drill, "native_dialog_drill", "dev", "off", "off|green|red_keys|red_release|red_offer_enter|red_reopen_answers",
    "VOTVCOOP_NATIVE_DIALOG_DRILL",
    "Drill (solo, one peer launched to the main menu, with the save slot row naming a save it may load): opens the end-of-session "
    "dialog and the install-problem dialog through their owners and a two-button sample, and answers each by a posted click "
    "on its button and by Escape and Enter through the window, judging that it closed, that the right handler ran once and "
    "that no surface stays pinned; loads the save, opens the end-of-session dialog over the world and judges the input "
    "hand-over (the cursor shown) and its return on the answer; opens the custom-content offer, at the menu and over the "
    "world, with a token the policy refuses (nothing is applied or remembered), and judges through the answers it posts that "
    "Enter answers nothing, a click on its Pictures check unticks it, Download posts Pictures=No and closes it, and Escape "
    "posts Not now; and, at the menu, that three presses answer nothing, each after a control that must answer or the leg is INVALID: a click "
    "on the window over Download's hidden upper half (control: the window's protection off), a click in place on a Download "
    "rebuilt as its own window with new numbers (control: appearance window 0, check: 5000 ms; the untick survives the rebuild and a walked click then "
    "answers), and a walked click soon after the offer appeared (control: window 0; check: 5000 ms, and the dialog says it ignored "
    "it); every other click waits until the dialog takes clicks; then, as a client of a host with no key, answers Yes and then "
    "No, opens the offer again after each and judges that its left button reads Back, that the Pictures tick says the answer "
    "and that Escape leaves the answer in force; then travels back to the menu with a dialog open and judges that the travel took it down and unpinned "
    "it. One picture per dialog under coop-screenshots/. Says `rig: VERDICT native_dialog PASS`, or FAIL naming the check "
    "at the first failure. 'red_keys' (developer red arm, never set) leaves the key sink off, so Escape and Enter answer "
    "nothing and the first key answer FAILs; 'red_release' (developer red arm, never set) skips the release at a level "
    "travel, so the last leg FAILs; 'red_offer_enter' (developer red arm, never set) leaves Enter answering the offer, so "
    "the offer's Enter check FAILs; 'red_reopen_answers' (developer red arm, never set) makes Back in a reopened window answer "
    "No, so the reopened offer's Escape after a Yes FAILs. Writes nothing.")
