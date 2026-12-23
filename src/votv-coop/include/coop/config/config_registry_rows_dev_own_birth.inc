// coop/config/config_registry_rows_dev_own_birth.inc -- the [dev] rows of the own-birth drill (coop/dev/own_birth_drill): its
// arms and its reds. Included by config_registry_rows_dev_siblings.inc after the roach rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(own_birth_drill, "own_birth_drill", "dev", "off", "off|husk|forest", "VOTVCOOP_OWN_BIRTH_DRILL",
    "Drill, what the game makes round one player alone; set on the host and ONE client, and VOTVCOOP_CAN_DIR on both. husk -- "
    "the host adds roaches round its player and the client crushes one with the game's own tryCrush. forest -- the client "
    "runs its pinecone spawner's own tick until it drops something. The host must then hold that prop by its key, with the "
    "game's lifespan on it (300 s for a husk, 600 s for a drop): 'rig: VERDICT own-birth-husk' or 'own-birth-forest'. It "
    "MUTATES the world.")
CFG_FLAG(own_birth_off, "own_birth_off", "dev", false, "VOTVCOOP_OWN_BIRTH_OFF",
    "Developer red arm of the own-birth drill: never set; the client. The birth is recognised and not admitted, so it stays "
    "this client's own and the drill must FAIL.")
CFG_FLAG(own_birth_life_off, "own_birth_life_off", "dev", false, "VOTVCOOP_OWN_BIRTH_LIFE_OFF",
    "Developer red arm of the own-birth drill: never set; the host. The host's copy is given no lifespan, so it never ends "
    "and the drill must FAIL.")
