// coop/config/config_registry_rows_dev_noise.inc -- the [dev] rows of the noise drill (coop/dev/noise_drill): the switch, the
// speech file it plays and the red. Included by config_registry_rows.inc after the voice engine's rows. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(noise_drill, "noise_drill", "dev", false, "VOTVCOOP_NOISE_DRILL",
    "Drill (one peer, in the menu or a world, no session needed; 'rig: VERDICT noise PASS|FAIL|INVALID'): the microphone's noise "
    "suppression, fed a clip through the real capture in open mic (threshold -50 dB): 5 s of pink noise with a click every 400 ms, "
    "then the speech of noise_drill_wav over the same noise. PASS when no frame of the noise part is sent, the suppressor's "
    "output after its first second is 15 dB or more under its input, at least 80 % of the loud speech frames are sent, the first "
    "within 300 ms of the first loud one, and the median time of one frame of the suppressor is at most 4 ms. INVALID when the file "
    "does not read or the model does not load.")
CFG_STRING(noise_drill_wav, "noise_drill_wav", "dev", "", "VOTVCOOP_NOISE_DRILL_WAV", false,
    "The speech of the noise drill (with noise_drill): the path of a RIFF WAV file, 48 kHz mono 16-bit PCM. Made on the rig; no "
    "such file ships.")
CFG_ROWFLAGS(noise_drill_wav, kRowPersonText)
CFG_ENUM(noise_drill_red, "noise_drill_red", "dev", "off", "off|suppress", "VOTVCOOP_NOISE_DRILL_RED",
    "Developer red arm of the noise drill: never set. suppress: the drill's capture has voice.noise_suppression off, so the noise "
    "opens the microphone and the drill must say FAIL in the noise part.")
