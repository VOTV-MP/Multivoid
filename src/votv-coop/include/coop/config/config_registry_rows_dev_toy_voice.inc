// coop/config/config_registry_rows_dev_toy_voice.inc -- the [dev] rows of the toy voice drill (coop/dev/toy_voice_drill): the
// switch and its two reds. The speech it says is noise_drill_wav (config_registry_rows_dev_noise.inc). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.
CFG_FLAG(toy_voice_drill, "toy_voice_drill", "dev", false, "VOTVCOOP_TOY_VOICE_DRILL",
    "Dev: the drill of the repeater toy's voice, on all THREE peers (host, A, B), with a guest that leaves and rejoins. No capture "
    "device is opened and the game's output is blanked on every peer, or the drill ends INVALID before its first press. Its header "
    "(coop/dev/toy_voice_drill.h) has the steps and the run line. Verdict: `rig: VERDICT toy-voice`. MUTATES the world: sets down "
    "four toys, destroys one, and holds the game's save switch off until the process ends.")
CFG_FLAG(toy_voice_mute_off, "toy_voice_mute_off", "dev", false, "VOTVCOOP_TOY_VOICE_MUTE_OFF",
    "Dev: the toy voice drill's red, set on every peer: never in play. The host's mute neither ends a toy's play nor refuses the "
    "next one. In force only with toy_voice_drill set.")
CFG_FLAG(toy_voice_person_off, "toy_voice_person_off", "dev", false, "VOTVCOOP_TOY_VOICE_PERSON_OFF",
    "Dev: the toy voice drill's red, set on every peer: never in play. A toy channel skips the volume a player gave its owner. In "
    "force only with toy_voice_drill set.")
