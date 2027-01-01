// coop/config/config_registry_rows_dev_explosion.inc -- the [dev] rows of the explosion lane: its drill's arms,
// the host's birth line and the red arms of its selftests. Included by config_registry_rows_dev.inc before the PI and
// NB rows, which stay the last ones, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(explosion_drill, "explosion_drill", "dev", "off", "off|dissolve|apply|coast|spawn_malformed|source_host|source_client|source_shots"
    "|request_rocket|request_sticky|request_detonate|request_detonate_switch|request_hand|request_hand_poop"
    "|request_hand_soap|request_pipe|request_self|request_thrown|request_switch|request_expiry|request_rocket_early"
    "|request_witch|request_rocket_rapid|request_hand_rifle|request_hand_lemonade|request_hand_relit|request_hand_antique"
    "|fuse_client",
    "VOTVCOOP_EXPLOSION_DRILL",
    "Drill, the explosion lane's arms; each runs the roles it names. dissolve (the CLIENT acts, the host only "
    "hosts): a bomb barrel is spawned and broken once while the client's world loads and once in the loaded world; "
    "its explosion must be dissolved at its birth (matched by class name while the class table is unresolved in "
    "the load, by class in the world), must never run its begin-play, and its unfinished actor must be gone. apply "
    "(HOST and CLIENT): the host blasts the three explosion classes ahead of the client; the client must apply "
    "each once, narrow its force, refuse its rune check and drop nothing. coast (HOST and CLIENT): four papers lie "
    "between the blast and the client's puppet; at least two client copies must fly, all four must rest again "
    "and none may still be driven. spawn_malformed (HOST and CLIENT): the host "
    "sends one valid explosion and four with a broken field; the client must drop each by its reason. source_host "
    "and source_client (a measurement, no verdict): the named role walks the legs grenade, pipebomb, rocket and "
    "sticky through the game's hand verbs, then, on the host only (a client's salt rocket is the host's to light), "
    "saltrocket (spawned in the world and lit by its attemptIgnite, attached to a simulating parent, then free), "
    "then sticky_parent (a sticky bomb stuck to a physics prop that is "
    "moved, then destroyed) and selfpill (the acting player lit while gasoline-pilled); the other role only "
    "reads and reports; each leg prints one measurement line (a leg may add note lines) and the run ends on a source "
    "DONE line. source_shots (HOST and CLIENT, measure legs, a PASS once every leg measured, INVALID on a bound): "
    "both roles hold the minigun and the pistol in turn and print how many shots the game's fire body ran and how "
    "fast (the minigun held down for 60 calls, the pistol clicked on 40 ticks); then the host fires its rpg and the "
    "client prints whether the rocket crossed as a prop and whether the blast reached it, the host whether its "
    "spawn watcher expressed the rocket. The request_ arms (HOST and CLIENT, a verdict): the client's game causes one explosion of its own "
    "through the game's hand verbs (a rocket, a sticky bomb, twelve sticky bombs detonated by the launcher's "
    "RMB or by switching hands, a held grenade (plain, poop or soap), lemonade or pipe bomb, a rifle fired in the hand, the pilled player lit, a "
    "thrown grenade as a control, thirteen hand swaps then a rocket, a rocket that expires unrequested, and request_witch: the host spawns a "
    "witch car and the client walks to it, sits in it and fires its rocket); each "
    "half counts its own lane and the host's blast must reach the client once: a count past its want is FAIL at once, one still short at the 120 s bound is INVALID, on every request arm. request_rocket_rapid is the rocket arm with "
    "the rapid launcher (prop_funGun_rpg_rapid_C, a subclass of the plain one) in the client's hand: nothing is staged for the "
    "host, which says 'held-class: <cls> listed on the host: yes|no', and its shots judge must take the shot (one report judged, no refusal); the red is the host's held_class_exact, "
    "FAIL at the host's first refusal. Run it on a fresh host world. request_hand_relit takes a lemonade whose record already "
    "carries a running fuse of 6 s, as one lit, put away and taken out again, and request_hand_antique an antique grenade: "
    "neither presses a key, and each wants one request and one blast. In both the host reads its copy's timer once "
    "(none running is INVALID) and cuts it 2 s short, so the copy reaches its end before the client's own; their red is the "
    "host's hand_blast_red=copy, FAIL at the second blast. fuse_client (HOST and CLIENT, a verdict): the "
    "client throws a grenade, a pipe bomb and a grenade with 0.05 s of fuse left, each after the one before is over; "
    "the host holds each copy's fuse 0.5 s longer (the third's at 0.5 s). 'rig: VERDICT explosion-fuse' is PASS from "
    "the client once every throw had a blast of the host's applied there and left no copy, FAIL from the host at the "
    "first that ended with no blast, INVALID on a bound. Its red is the client's prop_act_port_gate_off.")
CFG_ENUM(hand_blast_red, "hand_blast_red", "dev", "off", "off|ask|judge|copy", "VOTVCOOP_HAND_BLAST_RED",
    "Red arms of explosion_drill's request_hand arms. ask (on the CLIENT): the blast of an item in its hand is not asked of "
    "the host, FAIL from the client. judge (on the HOST): the hand is asked for an item it never holds, FAIL from the host "
    "at the refusal (no_explosive). copy (on the HOST): a copy in another player's hand runs its fuse out; with "
    "request_hand_relit or request_hand_antique, FAIL at the second blast.")
CFG_FLAG(explosion_birth_log, "explosion_birth_log", "dev", false, "VOTVCOOP_EXPLOSION_BIRTH_LOG",
    "Off by default. When on, a host or single-player game logs one line per explosion born, naming the class of "
    "the Blueprint that spawned it (the client already logs this when it dissolves one, and adds where the "
    "dissolved actor stands). It reads the class of "
    "every Blueprint deferred spawn on the host, so leave it off outside a measurement run.")
CFG_FLAG(selftest_break_hand_history, "selftest_break_hand_history", "dev", false, "VOTVCOOP_SELFTEST_BREAK_HAND_HISTORY",
    "Red arm of the hand history selftest: its first Note is skipped, so every check that reads that hold must fail.")
CFG_FLAG(selftest_break_explosion_recipe, "selftest_break_explosion_recipe", "dev", false, "VOTVCOOP_SELFTEST_BREAK_EXPLOSION_RECIPE",
    "Red arm of the explosion recipe selftest: the player's row reads the unclamped level, so the clamp checks must fail.")
