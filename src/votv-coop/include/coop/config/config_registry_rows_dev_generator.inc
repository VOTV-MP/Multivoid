// coop/config/config_registry_rows_dev_generator.inc -- the [dev] rows of the portable generator's drill
// (coop/dev/generator_drill): the drill and its red arms. Included by config_registry_rows_dev_woodchipper.inc after its
// rows (the gas can's row is there), so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(generator_drill, "generator_drill", "dev", "off", "off|1", "VOTVCOOP_GENERATOR_DRILL",
    "Drill, a client's pour and switch at a portable generator are judged by the host; set on BOTH peers, with "
    "VOTVCOOP_CAN_DIR on both and the rig's --rejoin. 1 -- the host spawns a prop_generatorP_C and, later, a big full gas "
    "can beside the client's player, which the director walks to the host. The client takes a plain gas can into its "
    "hand and pours it (g1: the host's fuel rises once by what the client's copy gained, and the copy follows the host), "
    "presses the switch (g2: refused on its copy and asked; the host's generator runs and the copy shows it), empties its "
    "hand and takes the big can by the game's own grab; the host drains its own copy of that can and the pour is refused as an "
    "empty can (g3b), then the host puts the content back and the pour is taken (g3). In g4 "
    "the host switches the generator off by the game's verb and the client leaves; the host cuts the returning client's "
    "world, switches the generator on, and the join replay must carry that state: the rejoined copy must read the host's "
    "fuel and switch after its first applied state (VOTVCOOP_GENERATOR_DRILL_REJOIN=1 in the second life). Each leg is "
    "decided by the host's own count of the intent done or refused, and the first FAIL ends the drill: 'rig: VERDICT "
    "generator PASS|FAIL|INVALID', PASS at g4; a bound passing says INVALID. It MUTATES the world. Run it on a fresh "
    "host world. Reds, on the host: generator_judge_off (FAIL at g1), generator_carried_bound_off (FAIL at g3b), "
    "gascan_exact_class (FAIL at g3b, the carried can first poured) and "
    "generator_join_off (FAIL at g4).")
CFG_FLAG(generator_join_off, "generator_join_off", "dev", false, "VOTVCOOP_GENERATOR_JOIN_OFF",
    "Developer red arm of the generator drill (g4): set on the HOST, never in play. The host's join replay skips the "
    "portable generators, so a joiner is sent none of their states and its copy keeps what the capture held: the drill "
    "must FAIL at the join, when the host's replay ran and queued no generator state.")
CFG_FLAG(generator_judge_off, "generator_judge_off", "dev", false, "VOTVCOOP_GENERATOR_JUDGE_OFF",
    "Developer red arm of the generator drill: set on the HOST, never in play. The host refuses every GeneratorIntent, "
    "so a client's pour and switch cross nowhere and its copy is put back to the host's state: the drill must FAIL at "
    "the pour.")
CFG_FLAG(generator_carried_bound_off, "generator_carried_bound_off", "dev", false, "VOTVCOOP_GENERATOR_CARRIED_BOUND_OFF",
    "Developer red arm of the generator drill (g3b): set on the HOST, never in play. The host's judge of a pour from a "
    "carried can does not read the can's content, so a can the host holds nothing of fills the tank all the same: the "
    "drill must FAIL at g3b, when the tank rises.")
