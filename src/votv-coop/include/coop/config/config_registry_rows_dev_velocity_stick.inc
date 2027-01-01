// coop/config/config_registry_rows_dev_velocity_stick.inc -- the [dev] rows of the blade stick lane (coop/props/velocity_stick):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(velocity_stick_off, "velocity_stick_off", "dev", false, "VOTVCOOP_VELOCITY_STICK_OFF",
    "Developer red arm of the stick drill's host arm (BOTH peers): never set. The lane takes no watch, so each copy sticks its "
    "blade on its own hit as before and the drill must say FAIL (the client's copy of the host's stuck blade hangs from nothing).")
CFG_FLAG(velocity_stick_ask_off, "velocity_stick_ask_off", "dev", false, "VOTVCOOP_VELOCITY_STICK_ASK_OFF",
    "Developer red arm of the stick drill's client arm (the CLIENT): never set. A blade this client drives sticks on its own copy "
    "and asks nothing of the host, so the host's copy hangs from nothing and the drill must say FAIL (the host was never asked).")
CFG_FLAG(velocity_stick_judge_off, "velocity_stick_judge_off", "dev", false, "VOTVCOOP_VELOCITY_STICK_JUDGE_OFF",
    "Developer red arm of the stick drill's forged arm (the HOST): never set. The host does not check that the asker drives the "
    "blade nor that its stick lies near the host's copy, so a forged ask sticks the host's blade and the drill must say FAIL.")
CFG_FLAG(velocity_stick_join_off, "velocity_stick_join_off", "dev", false, "VOTVCOOP_VELOCITY_STICK_JOIN_OFF",
    "Developer red arm of the stick drill's join arm (the HOST): never set. A joiner is sent no stuck blade at its world-ready, "
    "so its copy is frozen by its row but hangs from nothing and the drill must say FAIL (the joiner's copy is not attached).")
CFG_FLAG(velocity_stick_hung_off, "velocity_stick_hung_off", "dev", false, "VOTVCOOP_VELOCITY_STICK_HUNG_OFF",
    "Developer red arm of the stick drill's client arm, at its end (the HOST): never set. The host frees no blade when what it "
    "hung from ends, so its blade stays frozen after the guest pockets the crystal and the drill must say FAIL.")
CFG_ENUM(velocity_stick_drill, "velocity_stick_drill", "dev", "off", "off|host|client|forged|join|all",
    "VOTVCOOP_VELOCITY_STICK_DRILL",
    "Drill (every peer, the same value; host, slot 1 and, for join, slot 2 joining after slot 1's join window): a thrown blade's "
    "stick is the host's. The host lays a screwdriver 1.5 m before slot 1's puppet; the verdict is 'rig: VERDICT vstick "
    "PASS|FAIL|INVALID' on the host, at the word it judges, a bound passing says INVALID. host: the host's own hard hit along "
    "the blade sticks its copy into a crystal, and slot 1's copy must be frozen and hang from its copy of the crystal (red "
    "velocity_stick_off on both). client: slot 1 claims the blade's sync, sticks its own copy into its copy of a crystal and asks "
    "the host, which must grant it and hang its copy from its crystal; then slot 1 takes a second blade by the use key, throws it "
    "at the crystal by the fire key (a throw that rests unstuck is given its Hit on the crystal by the drill, and the lines say "
    "so; INVALID when its row did not end at rest or its own Hit was never seen), and the host "
    "must grant that stick too; then slot 1 pockets the crystal, and the host's first blade and "
    "slot 1's copy of it must be loose (reds velocity_stick_ask_off on the client, velocity_stick_hung_off on the host). forged: slot 1 sends a raw "
    "VelocityStickAsk for the host's blade, which it does not drive; the host must refuse it and keep its copy free (red "
    "velocity_stick_judge_off on the host). join: the host sticks the blade into a crystal before slot 2 joins; slot 2's copy must "
    "be frozen and hang from its copy of the crystal (red velocity_stick_join_off on the host). A client that cannot go on says "
    "why, and the verdict is INVALID under that reason. all: client, host and forged "
    "in one game; with velocity_stick_ask_off, "
    "velocity_stick_judge_off or velocity_stick_hung_off set on every peer a failed leg is recorded and the next runs, and the verdict names every one. "
    "Lines tagged [VSTICK-DRILL].")
