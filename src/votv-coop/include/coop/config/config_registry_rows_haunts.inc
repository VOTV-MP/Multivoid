// coop/config/config_registry_rows_haunts.inc -- the strange things on the radio (coop/voice/radio_haunt) and the far doubles
// (coop/player/far_double). Included by config_registry_rows.inc in its place, whose entry forms these are.

CFG_FLAG(voice_radio_haunts, "voice.radio_haunts", "voice", true, "VOTVCOOP_VOICE_RADIO_HAUNTS",
    L10N_MARK("On: walkie-talkies sometimes, rarely, play what nobody is saying now. A friend's old phrase is one of them: voices "
              "are kept only in memory, only until the game ends. Off: nothing is kept and nothing plays."))
CFG_SCOPE(voice_radio_haunts, Server)
CFG_PLACE(voice_radio_haunts, Settings)
CFG_ROWFLAGS(voice_radio_haunts, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_radio_haunts, L10N_MARK("Strange things on the radio"))
CFG_FLAG(voice_no_echo, "voice.no_echo", "voice", false, "VOTVCOOP_VOICE_NO_ECHO",
    L10N_MARK("On: what you say on the radio is never kept by the others and never played again."))
CFG_SCOPE(voice_no_echo, Machine)
CFG_PLACE(voice_no_echo, Settings)
CFG_LABEL(voice_no_echo, L10N_MARK("Don't repeat my voice"))
CFG_FLAG(world_doubles, "world.doubles", "world", true, "VOTVCOOP_WORLD_DOUBLES",
    L10N_MARK("On: now and then, rarely, a player may see a friend far off who is somewhere else. The radio is the way to find out. "
              "Only with two or more players."))
CFG_SCOPE(world_doubles, Server)
CFG_PLACE(world_doubles, Settings)
CFG_ROWFLAGS(world_doubles, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_doubles, L10N_MARK("Doubles"))
