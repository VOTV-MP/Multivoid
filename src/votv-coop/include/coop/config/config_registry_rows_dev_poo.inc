// coop/config/config_registry_rows_dev_poo.inc -- the [dev] rows of the poo drill: the drill and its red arm. Included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(poo_drill, "poo_drill", "dev", "off", "off|effect|toilet|bucket", "VOTVCOOP_POO_DRILL",
    "Drill, what a guest's own body leaves; set on ALL THREE peers (one host, two clients) with VOTVCOOP_CAN_DIR on all, and "
    "prop_birth_key_probe=1 on client 1. effect -- client 1's poo effect is added and ended by the game's own verbs. toilet -- "
    "client 1 uses the base's toilet until it has left both a poo and a kidney stone. bucket -- client 1 uses a bucket while "
    "tired. The host and client 2 must hold each prop by its key, class and name: the host says 'rig: VERDICT poo-<arm> PASS'. "
    "Client 1 says FAIL when its poo's birth is dropped at the drain.")
CFG_FLAG(poo_authorship_off, "poo_authorship_off", "dev", false, "VOTVCOOP_POO_AUTHORSHIP_OFF",
    "Developer red arm of the poo drill: never set (CLIENT). What the poo effect, a toilet and a bucket leave is not admitted "
    "as a player's birth, so it stays on this client alone and every arm must FAIL.")
