// coop/config/config_registry_rows_dev_lobby_facts.inc -- the [dev] rows of the lobby-facts drill (coop/dev/lobby_facts_drill): its
// role and its red arm. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(lobby_facts_drill, "lobby_facts_drill", "dev", "off", "off|host|client", "VOTVCOOP_LOBBY_FACTS_DRILL",
    "Drill, two peers against a REAL master on loopback (the server crate's coop-master), VOTVCOOP_CAN_DIR on "
    "both, VOTVCOOP_NET_MASTER_CUSTOM=127.0.0.1:<port> on both ('rig: VERDICT lobby-facts PASS|FAIL|INVALID'). host -- the "
    "env host (scenario play, net.role host): it lists its lobby, and when the client's find has passed it turns "
    "net.list_names off for the session and waits for the master to answer the beat that asks for; then it flips net.cheats "
    "for the session (5). client -- a peer at the main menu (scenario menu, no net.role): it refreshes the list until the "
    "host's row shows day, mode, custom and cheats with no guest in (step 0), joins (1), reads the lobby's detail until it holds the host's nick with its flag and its own, each "
    "seconds-in-game within the time it measured (2), finds the host's nick by its first 3 letters (3), then after the "
    "host's beat with the names off asks the detail again: it must say names_hidden with no player, and a find of the "
    "same letters must miss (4); then the host's cheats switch must ask for a beat within 5 s, and one of the three list "
    "reads after the answered beat must show the new word (5). A client run with net.show_my_name off must not be in the detail (the count stays 2).")
CFG_ENUM(lobby_facts_red, "lobby_facts_red", "dev", "off", "off|names_leak|self_hide_off|cheats_unasked", "VOTVCOOP_LOBBY_FACTS_RED",
    "Developer red arm of the lobby-facts drill; never set; the HOST. names_leak -- the host announces names: true with "
    "its players while its list-names switch is off, so step 4's detail carries nicks and the drill must FAIL there. "
    "self_hide_off -- the host ignores the join's hide-my-name bit, so a client that hides is listed and the drill must "
    "FAIL at step 2. cheats_unasked -- a change of the cheats switch asks for no beat, so the drill must FAIL at step 5.")
