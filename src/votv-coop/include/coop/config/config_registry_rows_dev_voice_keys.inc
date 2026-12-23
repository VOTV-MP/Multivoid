// coop/config/config_registry_rows_dev_voice_keys.inc -- the [dev] rows of the voice keys' drill. Included by
// config_registry_rows_dev_siblings.inc, so it keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(voice_key_drill, "voice_key_drill", "dev", false, "VOTVCOOP_VOICE_KEY_DRILL",
    "[dev] Two players, the host acts: the voice keys typed in the world, at the server console, into the laptop's search "
    "field and at the signal desk (needs voice.test_tone=1 and voice.mode=ptt).")
CFG_FLAG(voice_text_gate_off, "voice_text_gate_off", "dev", false, "VOTVCOOP_VOICE_TEXT_GATE_OFF",
    "[dev] The voice key drill's red: a voice key's press does not ask the game's text fields, so a G typed at the server "
    "console is taken and the drill must FAIL.")
