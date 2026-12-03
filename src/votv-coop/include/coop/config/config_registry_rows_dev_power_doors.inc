// coop/config/config_registry_rows_dev_power_doors.inc -- the [dev] rows of the drills of the power-fed interactables: the door,
// blackout, light and keypad drills and their arms. Included by config_registry_rows_dev.inc at the place the rows stood, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(door_drill, "door_drill", "dev", false, "VOTVCOOP_DOOR_DRILL",
    "Drill (BOTH peers): the client walks with the bot director to the nearest door its navmesh "
    "reaches and uses it as a player does -- three presses, each followed by a stay in its sensor until "
    "the door's own next check (stepped in from outside it mid-swing, from outside after the swing, "
    "from the approach point) and a walk away, then a weapon's hits; each peer logs every change in "
    "what each door's own sensor holds, puppets and local players apart, and its open flag, and the "
    "walked door's own sensor events. Lines tagged [DOOR-DRILL].")
CFG_FLAG(door_drill_host, "door_drill_host", "dev", false, "VOTVCOOP_DOOR_DRILL_HOST",
    "With door_drill: the walker runs on the HOST instead of the client, so its own player in its own "
    "door is single player's reading of the same phases -- the control for the client's run.")
CFG_ENUM(door_drill_arm, "door_drill_arm", "dev", "off", "off|dent|dent-swing|dent-join", "VOTVCOOP_DOOR_DRILL_ARM",
    "Drill (BOTH peers, with door_drill_door naming the door; no walker): the HOST hits the shut door once and sends "
    "the leaves it stands with, and the client judges that its copy at rest stands within 1 cm of them. dent: a door "
    "at rest. dent-swing: the host closes the door and hits it as that swing ends, so the dent reaches a copy still "
    "swinging, which must hold it (INVALID when the copy was at rest). dent-join: the host acts as dent in the first "
    "life, whose client prints `client dent-join LIFE 1 DONE` and no verdict; with --rejoin the host sends a marker of "
    "its own to the joiner once its snapshot is sent, and the joiner's copy must stand where the host's dented door "
    "does. One `rig: VERDICT door-dent[-swing|-join] PASS|FAIL|INVALID` line, said by the client; lines tagged "
    "[DOOR-DRILL].")
CFG_FLAG(door_dent_send_off, "door_dent_send_off", "dev", false, "VOTVCOOP_DOOR_DENT_SEND_OFF",
    "Red arm for door_drill_arm (HOST): a dent at rest is kept and not sent, so the drill's marker reaches a client "
    "whose copy was never dented and must FAIL.")
CFG_FLAG(door_dent_replay_off, "door_dent_replay_off", "dev", false, "VOTVCOOP_DOOR_DENT_REPLAY_OFF",
    "Red arm for door_drill_arm=dent-join (HOST): the connect replay sends a joiner no dent (logged once), so the "
    "joiner's copy is undented and must FAIL.")
CFG_FLAG(door_dent_pending_off, "door_dent_pending_off", "dev", false, "VOTVCOOP_DOOR_DENT_PENDING_OFF",
    "Red arm for door_drill_arm=dent-swing (CLIENT): a dent for a copy that swings, or for a door not indexed yet, "
    "is dropped as it was before the hold, so the copy ends undented and must FAIL.")
CFG_FLAG(blackout_drill, "blackout_drill", "dev", false, "VOTVCOOP_BLACKOUT_DRILL",
    "Drill (BOTH peers): once a client's world is ready the host lights the power panel's light groups and "
    "shuts its blackout doors, then fires the solar event, cutting every breaker on both peers (the client "
    "replays it), turning the groups off and opening the doors on their lanes; each peer's DONE comes once "
    "its own copy reads every breaker cut, every group off and every blackout door open. For the lanes' dev "
    "probe (channel_shadow_probe=1) to watch a blackout that changes what they carry. Lines tagged "
    "[BLACKOUT-DRILL]; the client's DONE line ends it. MUTATES the world (the power), so it is armed per run.")
CFG_STRING(blackout_drill_door, "blackout_drill_door", "dev", "", "VOTVCOOP_BLACKOUT_DRILL_DOOR", false,
    "With blackout_drill: the object name of a door the blackout does not open (e.g. door11_207, the base "
    "bedroom's). The host shuts it before the fire and makes it inactive once its breakers read cut, if the "
    "blackout left it active; once the client's copy reads the blackout it walks to that door and presses "
    "it, which runs on the host, and the door must open by hand, as single player opens an inactive door "
    "while the lights' power is off. Empty skips the leg.")
CFG_FLAG(blackout_drill_control, "blackout_drill_control", "dev", false, "VOTVCOOP_BLACKOUT_DRILL_CONTROL",
    "With blackout_drill and blackout_drill_door: the control for the door leg. No fire: the host makes the "
    "named door inactive with the power on, and the client's press, run on the host, must leave it shut, as "
    "single player's own clause does while the lights have power.")
CFG_FLAG(light_drill, "light_drill", "dev", false, "VOTVCOOP_LIGHT_DRILL",
    "Drill (BOTH peers): the light switch with the lowest key in the switch lane whose group the group "
    "lane names and whose breaker is on, pressed by the client through the switch's own use() -- its "
    "own copy of the group must not move -- and back by the host whenever a client's press moved its "
    "group; each peer logs every change of the group. Lines tagged [LIGHT-DRILL]; the client's DONE "
    "line ends it.")
CFG_FLAG(keypad_drill, "keypad_drill", "dev", false, "VOTVCOOP_KEYPAD_DRILL",
    "Drill (BOTH peers): the client walks to the nearest keypad that gates a door and types the "
    "password through the numpad, a numpad cancel after two digits and a wrong code on the keys, each "
    "ended by its own copy landing on the host's verdict with the gated door's power; the host logs "
    "every keypad's changes. Lines tagged [KEYPAD-DRILL]; the client's DONE line ends it.")
CFG_STRING(keypad_drill_blackout, "keypad_drill_blackout", "dev", "", "VOTVCOOP_KEYPAD_DRILL_BLACKOUT", false,
    "With keypad_drill: restore -- the host breaks a generator as the client's world is ready, the client walks "
    "only once its copy reads the blackout, the host restores the power (the repair, the light's breaker on) "
    "once the client stands at a keypad, and the client types only once its copy reads the power back, its keys "
    "pressed through the click that needs the light's power; stale -- the same, then the client's own light "
    "power written off, as the old power lane left a client, which its key legs must FAIL.")
