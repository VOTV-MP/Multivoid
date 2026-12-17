// ui/thanks_msgids.inc -- the thanks roll's headings that our catalogue translates, keyed by their English text.
//
// The master serves the thanks list (assets/thanks/thanks.txt), so a heading is data the release does not own:
// the roll looks each title up under the context named here, and a title missing from this table shows as the
// master sent it. A heading added to the file therefore shows English until a line is added below. The names under a
// heading are people and are never looked up. Included inside the array of thanks_roll.cpp.

// the line above the columns (the file's `title` key)
L10N_MARK_C("thanks title", "The people behind Multivoid"),

// the column headers (the file's section titles)
L10N_MARK_C("thanks section", "Supporters"),
L10N_MARK_C("thanks section", "Contributors"),
L10N_MARK_C("thanks section", "Testers"),
L10N_MARK_C("thanks section", "Team"),
