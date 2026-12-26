// coop/config/config_registry_rows_dev_voice_engine.inc -- the [dev] rows of the voice engine: the test tone's shape and the reds of
// the voice engine drill. Included by config_registry_rows.inc after the item-spawn rows. The entry forms are config_registry_rows.inc's.

CFG_INT(voice_engine_tone_hz, "voice_engine_tone_hz", "dev", 440, 100, 20000, "VOTVCOOP_VOICE_ENGINE_TONE_HZ",
    "Test tone (with voice.test_tone): the sine's frequency in hertz. The default is the tone voice chat has always sent; the voice "
    "engine drill sets 3000, where the game's own sound leaves the master mix quiet.")
CFG_INT(voice_engine_tone_on_ms, "voice_engine_tone_on_ms", "dev", 0, 0, 600000, "VOTVCOOP_VOICE_ENGINE_TONE_ON_MS",
    "Test tone (with voice.test_tone): how long each burst of tone lasts, in milliseconds; 0 = the tone never stops. With "
    "voice_engine_tone_off_ms it makes the talk spurts of the voice engine drill, sent through the real capture, encode and send path: "
    "the capture's own hangover keeps frames flowing for half a second after the tone, as a held key does.")
CFG_INT(voice_engine_tone_off_ms, "voice_engine_tone_off_ms", "dev", 0, 0, 600000, "VOTVCOOP_VOICE_ENGINE_TONE_OFF_MS",
    "Test tone (with voice_engine_tone_on_ms): the silence between two bursts, in milliseconds.")
CFG_FLAG(voice_engine_feed_off, "voice_engine_feed_off", "dev", false, "VOTVCOOP_VOICE_ENGINE_FEED_OFF",
    "Developer red arm of the voice engine drill (the listener's peer): never set. The engine voice makes its wave and component and "
    "appends nothing to the wave, so a speaker in range is silent; the drill's near arm must say FAIL at the spurt's end.")
CFG_FLAG(voice_engine_floor_off, "voice_engine_floor_off", "dev", false, "VOTVCOOP_VOICE_ENGINE_FLOOR_OFF",
    "Developer red arm of the voice engine drill (the listener's peer): never set. The engine voice's volume multiplier may reach zero "
    "beyond the voice range, where the engine culls the sound and does not play it again on the way back; the drill's return arm must "
    "say FAIL.")
CFG_FLAG(voice_engine_gain_off, "voice_engine_gain_off", "dev", false, "VOTVCOOP_VOICE_ENGINE_GAIN_OFF",
    "Developer red arm of the voice engine drill (the listener's peer): never set. The engine voice's volume multiplier stays 1 at "
    "every range, so a speaker beyond the voice range is heard in full; the drill's far arm must say FAIL.")
CFG_FLAG(voice_radio_hold, "voice_radio_hold", "dev", false, "VOTVCOOP_VOICE_RADIO_HOLD",
    "The radio key counts as held (with voice.test_tone): every frame this peer sends goes over the radio. The voice engine drill's "
    "camcorder arm, with this on its speaker's peer, records a radio voice.")
CFG_FLAG(voice_radio_flag_off, "voice_radio_flag_off", "dev", false, "VOTVCOOP_VOICE_RADIO_FLAG_OFF",
    "Developer red arm of the voice engine drill (the speaker's peer): never set. The radio key sends its frames without the radio "
    "flag, so the listener plays them positionally; the drill's radio and radio_far arms must say FAIL on the first frame.")
CFG_FLAG(voice_radio_ignores_mute, "voice_radio_ignores_mute", "dev", false, "VOTVCOOP_VOICE_RADIO_IGNORES_MUTE",
    "Developer red arm of the voice engine drill (the listener's peer, the host): never set. A radio spurt's volume skips the per-player "
    "volume, so a speaker muted for me is heard on the radio; the drill's radio arm, in its mute leg, must say FAIL.")
CFG_FLAG(voice_radio_jam_off, "voice_radio_jam_off", "dev", false, "VOTVCOOP_VOICE_RADIO_JAM_OFF",
    "Developer red arm of the voice engine drill (the HOST): never set. The host never jams the radios, so it relays every radio frame in "
    "an event; the drill's radio_jam and host_radio arms must say FAIL.")
CFG_FLAG(voice_jam_edge_off, "voice_jam_edge_off", "dev", false, "VOTVCOOP_VOICE_JAM_EDGE_OFF",
    "Developer red arm of the voice engine drill (the HOST): never set. The SAT console's edge is not registered, so the jam does not "
    "follow the count that `debug scrape` zeroes and stays up after the event; the drill's jam_ends arm must say FAIL.")
CFG_FLAG(voice_jam_drops_all, "voice_jam_drops_all", "dev", false, "VOTVCOOP_VOICE_JAM_DROPS_ALL",
    "Developer red arm of the voice engine drill (the HOST): never set. A jam drops every voice frame, proximity voice too, not only radio; "
    "the drill's jam_proximity arm must say FAIL.")
CFG_FLAG(voice_jam_tell_off, "voice_jam_tell_off", "dev", false, "VOTVCOOP_VOICE_JAM_TELL_OFF",
    "Developer red arm of the voice engine drill (the HOST): never set. No client is told that the radios are jammed, so a "
    "client's line reads its radio in an event; the drill's jam_notice arm must say FAIL.")
CFG_FLAG(voice_radio_away_off, "voice_radio_away_off", "dev", false, "VOTVCOOP_VOICE_RADIO_AWAY_OFF",
    "Developer red arm of the voice engine drill (every peer): never set. A radio frame from a player in another level is "
    "played; the drill's radio_away arm must say FAIL.")
CFG_FLAG(voice_class_off, "voice_class_off", "dev", false, "VOTVCOOP_VOICE_CLASS_OFF",
    "Developer red arm of the voice engine drill (the listener's peer, the host): never set. A voice wave keeps the engine's default sound "
    "class, which the game all but silences indoors; the drill's radio_indoor arm must say FAIL.")
CFG_FLAG(voice_class_ui, "voice_class_ui", "dev", false, "VOTVCOOP_VOICE_CLASS_UI",
    "Developer red arm of the voice engine drill (the listener's peer, the host): never set. A voice wave goes in the game's cl_ui sound "
    "class, whose volume is the player's interface slider; the drill's radio_indoor arm must say FAIL.")
CFG_FLAG(voice_reverb_on, "voice_reverb_on", "dev", false, "VOTVCOOP_VOICE_REVERB_ON",
    "Developer red arm of the voice engine drill (the listener's peer, the host): never set. A proximity voice is fed to the place's "
    "reverb, as the engine does by default; the drill's echo arm must say FAIL.")
CFG_FLAG(voice_walls_ask_one, "voice_walls_ask_one", "dev", false, "VOTVCOOP_VOICE_WALLS_ASK_ONE",
    "Developer red arm of the voice engine drill's walls_probe (the host): never set. Every question about the walls is answered one "
    "wall, so an open door still muffles; the arm must say FAIL.")
CFG_ENUM(voice_engine_drill, "voice_engine_drill", "dev", "off",
    "off|near|latency|far|return|mute|switch|camcorder|radio_indoor|echo|walls|walls_probe|radio|radio_far|radio_jam|jam_ends|jam_proximity|host_radio|jam_notice|radio_away", "VOTVCOOP_VOICE_ENGINE_DRILL",
    "Drill (BOTH peers, default off; mp.py smoke --clients 2 on a fresh game): voices played by the engine's own audio. The first client "
    "speaks a test tone in spurts through the real capture and send path (its voice.test_tone, voice.mode=activation and the "
    "voice_engine_tone_* rows: 3000 Hz, 2000 ms on, 1000 ms off), the second client mutes its microphone, and the host listens: it reads "
    "its own master submix at the tone's frequency every tick and is walked by the director along a NavMesh bearing from the speaker's "
    "puppet. The host sets voice.distance_cm to 1500 itself and resets it when the arm ends. near -- in range: PASS at the first reading past 4x the silent baseline in a "
    "spurt, FAIL at the spurt's end with none. latency -- as near, and the spurt's first decoded frame to that reading under 250 ms. far -- "
    "beyond the range: PASS at a spurt's end in which frames were appended and no reading passed 5% of the in-range reference, FAIL at "
    "the first that does. return -- (tone on 50000 ms) in one long spurt the host walks out of range and back: PASS when the voice is "
    "heard within 300 ms of the expected reading crossing 3x the baseline. mute -- the speaker muted for me: silent through a spurt, "
    "heard within 300 ms of the unmute. switch -- voice.through_game turned off mid-session: no engine voice for the next spurt, the "
    "master mix silent while the speaker is heard talking. camcorder -- the host records with the game's camcorder while the speaker "
    "speaks: PASS when the camcorder's wav holds the tone. radio_indoor -- (the speaker's voice_radio_hold on) the host reads the radio at "
    "the KPP gate, then beside the base's bed with the game's interface volume at zero: PASS when the bed's level is at least half the gate's "
    "and, with the game's Master volume at zero, the voice is at most 5% of that by the bed (reds: voice_class_off, voice_class_ui, voice_engine_gain_off). echo -- in range, what the mix still holds just after the voice stops, first with the game's "
    "no-reverb effect on, then with its outdoor one: PASS when the second is at most 2% of the voice (red: voice_reverb_on). near, latency, far, return, mute, switch, camcorder and echo run with voice.walls off (the host sets it for the session). walls -- (the args of near, voice.walls on) the host is walked to a place round the speaker with a clear line between the heads, then to one as far off (within 200 cm) with the line blocked, and reads the voice at each, divided by the distance gain there: PASS when the blocked one is at most 30% of the clear one and, with voice.walls then off for the session, at least 60% of it at the blocked place (red: VOTVCOOP_VOICE_WALLS=0 on the host). walls_probe -- a host alone, one process: the walls' geometry over made-up boxes, the ears over a speaker passing at 60 cm, a real door asked closed (0.8 or more) and opened by its own verb (0.5 or less), and one speaker's trace at most 0.3 ms (red: voice_walls_ask_one). The radio arms (the speaker's peer: voice.test_tone, voice.mode=ptt, the tone "
    "at voice_engine_tone_hz 3000; the listener the host, but in host_radio): each is a burst of exactly 50 frames after the listener's "
    "`voice-drill: go`, judged by the frames counted from it, by mode, at the stop marker or the first wrong frame. radio -- the burst "
    "plays as radio, 50 frames in one 2D spurt, none positional, and with the engine voice a second burst, the speaker muted for me, plays "
    "at the volume floor (red: voice_radio_ignores_mute). radio_far -- the same with the host walked beyond voice.distance_cm "
    "(1500). radio_jam -- the host fires ventKnocker and the burst plays nothing while the host dropped all 50. jam_ends -- after a jam "
    "the host runs the console's `debug scrape`, waits for the count to read 0, and the radio verdict follows. jam_proximity -- jammed, the "
    "burst is positional, 50 frames in an attached spurt. host_radio -- the host speaks on the radio in a jam, the first client alone "
    "judges: nothing of it played by the host's stop marker. The arms of a player's own jam (the host alone says the verdict): jam_notice -- the host's event starts while the first client joins; its burst on the radio key: the radios read as jammed there, it hears static and its line reads Radio interference; after the console's `debug scrape` the same burst reads You (radio) with no static, and a second event jams it again (red: voice_jam_tell_off on the host). radio_away -- two clients, every peer on the radio throughout (voice.test_tone, voice.mode=activation, voice_radio_hold): all hear each other, the first client visits the backrooms, where it and the two others refuse 50 radio frames of each other and play none and it hears static, and after the visit all play each other again (red: voice_radio_away_off on every peer). Verdicts: 'rig: VERDICT voice-engine-<arm> PASS|FAIL|INVALID'. Reds, on the "
    "host: voice_engine_feed_off (near), voice_engine_gain_off (far), voice_engine_floor_off (return), voice_radio_jam_off (radio_jam, "
    "host_radio), voice_jam_edge_off (jam_ends), voice_jam_drops_all (jam_proximity); on the speaker's peer: voice_radio_flag_off (radio, "
    "radio_far).")
