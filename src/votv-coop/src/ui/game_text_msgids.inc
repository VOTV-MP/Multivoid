// ui/game_text_msgids.inc -- the game's own names that our catalogue translates, keyed by their English text.
//
// The game's ru locres carries none of the 32 rule labels and one heading of seven, so a rule shows English in the
// game's own Russian UI. Our screens look each name up under the context named here (ui/game_text.cpp) and a name
// missing from this table shows as the game spells it. A rule the game adds later therefore shows English until a
// line is added below; the sink log (l10n_sink_log) names it. Included inside the array of game_text.cpp.

// rule labels (the pane's displayName text, or the label read from the rule's member name)
L10N_MARK_C("game rule", "\"Touch Grass\""),
L10N_MARK_C("game rule", "Change seasons weekly"),
L10N_MARK_C("game rule", "Custom content"),
L10N_MARK_C("game rule", "Daily task fine"),
L10N_MARK_C("game rule", "Day speed"),
L10N_MARK_C("game rule", "Difficulty"),
L10N_MARK_C("game rule", "Enable \"BitFit\""),
L10N_MARK_C("game rule", "Enable \"Cold Swap\""),
L10N_MARK_C("game rule", "Enable \"Hack\""),
L10N_MARK_C("game rule", "Enable \"Lights Out\" minigames"),
L10N_MARK_C("game rule", "Enable \"Math\""),
L10N_MARK_C("game rule", "Enable \"Maze\""),
L10N_MARK_C("game rule", "Enable \"Pipe\""),
L10N_MARK_C("game rule", "Enable \"Simon\""),
L10N_MARK_C("game rule", "Enable \"Slider\""),
L10N_MARK_C("game rule", "Enable \"Wires\""),
L10N_MARK_C("game rule", "Enable blood loss"),
L10N_MARK_C("game rule", "Enable coordinate radar decay"),
L10N_MARK_C("game rule", "Enable nightmares"),
L10N_MARK_C("game rule", "Enable permanent season"),
L10N_MARK_C("game rule", "Enable radio tower decay"),
L10N_MARK_C("game rule", "Enable seasonal events"),
L10N_MARK_C("game rule", "Enable transformer decay"),
L10N_MARK_C("game rule", "Enable water fall damage"),
L10N_MARK_C("game rule", "Experimental WIP"),
L10N_MARK_C("game rule", "Extreme combat"),
L10N_MARK_C("game rule", "Food fatigue"),
L10N_MARK_C("game rule", "Food spoiling"),
L10N_MARK_C("game rule", "Funny rule"),
L10N_MARK_C("game rule", "Permanent fog"),
L10N_MARK_C("game rule", "Permanent rain"),
L10N_MARK_C("game rule", "Permanent season"),
L10N_MARK_C("game rule", "Physics damage"),
L10N_MARK_C("game rule", "Physics events"),
L10N_MARK_C("game rule", "Secret setting A"),

// category headings of the rules pane
L10N_MARK_C("game rule group", "Basic"),
L10N_MARK_C("game rule group", "Challenges"),
L10N_MARK_C("game rule group", "Environment"),
L10N_MARK_C("game rule group", "Gameplay"),
L10N_MARK_C("game rule group", "Misc"),
L10N_MARK_C("game rule group", "Server minigames"),
L10N_MARK_C("game rule group", "World"),

// values of an enum rule, every enumerator the two enum rules (difficulty, permanent season) can cycle through
L10N_MARK_C("game rule value", "Easy++"),
L10N_MARK_C("game rule value", "Easy"),
L10N_MARK_C("game rule value", "Normal"),
L10N_MARK_C("game rule value", "Hard"),
L10N_MARK_C("game rule value", "Hard++"),
L10N_MARK_C("game rule value", "Summer"),
L10N_MARK_C("game rule value", "Autumn"),
L10N_MARK_C("game rule value", "Winter"),
L10N_MARK_C("game rule value", "Spring"),

// the game modes (ue_wrap/world/game_mode.cpp kNames: display text, logged as it stands)
L10N_MARK_C("game mode", "Story"),
L10N_MARK_C("game mode", "Infinite"),
L10N_MARK_C("game mode", "Tutorial"),
L10N_MARK_C("game mode", "Custom"),
L10N_MARK_C("game mode", "Sandbox"),
L10N_MARK_C("game mode", "Halloween"),
L10N_MARK_C("game mode", "Ambient"),
L10N_MARK_C("game mode", "Solar"),
