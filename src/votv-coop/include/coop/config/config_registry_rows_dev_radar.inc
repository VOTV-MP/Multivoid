// coop/config/config_registry_rows_dev_radar.inc -- the [dev] rows of the radar panel's module lane
// (coop/interactables/radar_mods_sync) and of its drill (coop/dev/radar_mods_drill): the drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(radar_mods_drill, "radar_mods_drill", "dev", false, "VOTVCOOP_RADAR_MODS_DRILL",
    "Drill (the host and BOTH clients, set on each): the radar panel's four module slots are the host's. The host plugs a colour "
    "module into its radar's first slot once the first client is world ready; that client's copy must show it at the host's "
    "word, and the second client, joining after, from its connect replay. The first client then sends a pull of the module "
    "from at least 15 m off, which the host must refuse as out of reach; it walks to the radar and presses the game's own pull, "
    "which the host runs: the host's slot and both clients' copies must empty. Between the second client's save cut and its "
    "world-ready the host plugs a second module, which that client must show from its connect replay alone. Last, the host "
    "drops a module before the radar; the first client grabs it and lets it go over a slot, and the host's copy must plug it, "
    "with neither client's copy plugging it itself. rig: VERDICT radar-mods, said by the host. Reds: radar_mods_state_off, "
    "radar_mods_snapshot_off, radar_mods_reach_off, radar_mods_ask_off, radar_mods_plug_off.")
CFG_FLAG(radar_mods_state_off, "radar_mods_state_off", "dev", false, "VOTVCOOP_RADAR_MODS_STATE_OFF",
    "Developer red arm of the radar module drill (the HOST): never set. The host tells no client its radar's slots at its "
    "updModules, so the first client's copy never shows the host's plug and the drill must say FAIL.")
CFG_FLAG(radar_mods_snapshot_off, "radar_mods_snapshot_off", "dev", false, "VOTVCOOP_RADAR_MODS_SNAPSHOT_OFF",
    "Developer red arm of the radar module drill's join leg (the HOST): never set. A joiner is sent no slots at its connect "
    "replay, so the module the host plugged after that joiner's save was cut is missing on its copy and the drill must say FAIL.")
CFG_FLAG(radar_mods_reach_off, "radar_mods_reach_off", "dev", false, "VOTVCOOP_RADAR_MODS_REACH_OFF",
    "Developer red arm of the radar module drill's forged pull (the HOST): never set. A client's pull is judged in reach wherever "
    "its sender stands, so a pull sent from far away runs and the drill must say FAIL.")
CFG_FLAG(radar_mods_ask_off, "radar_mods_ask_off", "dev", false, "VOTVCOOP_RADAR_MODS_ASK_OFF",
    "Developer red arm of the radar module drill (the CLIENTS): never set. A client's pull runs on its own copy and asks the host "
    "nothing, so the host's slot keeps its module and the drill must say FAIL at the client's press.")
CFG_FLAG(radar_mods_plug_off, "radar_mods_plug_off", "dev", false, "VOTVCOOP_RADAR_MODS_PLUG_OFF",
    "Developer red arm of the radar module drill's drop leg (the CLIENTS): never set. A module dropped on a client's copy plugs "
    "that copy by its own setUpgSlot, so the drill must say FAIL (the first client's copy plugged the dropped module itself).")
