// coop/config/config_registry_rows_dev_host_code.inc -- the [dev] rows of the host's join code (coop/session/host_code and its drill,
// coop/dev/host_code_drill). Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(k2_red_no_publish, "k2_red_no_publish", "dev", false, "VOTVCOOP_K2_RED_NO_PUBLISH",
    "Developer defect switch of the host-code drill's control-page step, which sets and clears it itself; never set. The host's code "
    "is held and its state is Code, but the Players page is never told.")
CFG_FLAG(k2_red_no_port, "k2_red_no_port", "dev", false, "VOTVCOOP_K2_RED_NO_PORT",
    "Developer defect switch of the host-code drill's control-port step, which sets and clears it itself; never set. The state is "
    "told to its listeners with no open port, so the Players page has none to show.")
CFG_FLAG(k2_red_renew_keeps, "k2_red_renew_keeps", "dev", false, "VOTVCOOP_K2_RED_RENEW_KEEPS",
    "Developer defect switch of the host-code drill's control-renew step, which sets and clears it itself; never set. New code asks "
    "nobody and applies nothing, so the answer comes back with the code it started with.")
CFG_FLAG(k2_red_no_announce, "k2_red_no_announce", "dev", false, "VOTVCOOP_K2_RED_NO_ANNOUNCE",
    "Developer defect switch of the host-code drill's control-announce step, which sets and clears it itself; never set. The hidden "
    "announce is never made, neither at the start nor when Online services come on, so the host has no code.")
CFG_FLAG(k2_red_insecure_sends, "k2_red_insecure_sends", "dev", false, "VOTVCOOP_K2_RED_INSECURE_SENDS",
    "Developer defect switch of the host-code drill's control-insecure step, which sets and clears it itself; never set. The create "
    "sent to a cleartext master off this machine carries a code and its tag.")
CFG_FLAG(k2_red_hidden_sends, "k2_red_hidden_sends", "dev", false, "VOTVCOOP_K2_RED_HIDDEN_SENDS",
    "Developer defect switch of the host-code drill's control-fields step, which sets and clears it itself; never set. A hidden row's "
    "create and beats carry the listed body (players, world, links, day, mode).")
CFG_FLAG(k2_insecure_local, "k2_insecure_local", "dev", false, "VOTVCOOP_K2_INSECURE_LOCAL",
    "Developer switch of the host-code drill's insecure arm; never set. A master on this machine counts as a cleartext master off it, "
    "so the local master answers while the host holds no code and sends none.")
CFG_ENUM(k2_drill, "k2_drill", "dev", "off", "off|all|insecure", "VOTVCOOP_K2_DRILL",
    "Developer drill of the host's join code (coop/dev/host_code_drill), run on the host against a local master that keeps codes. "
    "all = the whole feature in one hosted session that starts with Online services off (services off, on, fields, page, port, renew, "
    "hand-off to the client, off mid-game, session end), with a control step in front of five of them; the port step needs net.port off "
    "the default (mp.py --port), and on the default the run ends INVALID; insecure = a master that counts "
    "as cleartext off this machine, started with Online services off, a control step first. Each step is judged at its own event and "
    "prints '[K2-DRILL] step <name> PASS'; the run ends with one 'rig: VERDICT host-code PASS|FAIL|INVALID'. off = no drill.")
