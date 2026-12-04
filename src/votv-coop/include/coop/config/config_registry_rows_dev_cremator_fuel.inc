// coop/config/config_registry_rows_dev_cremator_fuel.inc -- the [dev] rows of the cremator fuel lane: its red arms. Included by
// config_registry_rows_dev_siblings.inc after the cremator rows, so each row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(cremator_valve_ask_off, "cremator_valve_ask_off", "dev", false, "VOTVCOOP_CREMATOR_VALVE_ASK_OFF",
    "Developer red arm of the cremator fuel drill's valve arm (the CLIENT): never set. A client's press of the fuel valve runs "
    "on its own copy and asks nothing of the host, so the host's valve stays shut and the drill must say FAIL (the valve press "
    "did not reach the host).")
CFG_FLAG(cremator_fill_publish_off, "cremator_fill_publish_off", "dev", false, "VOTVCOOP_CREMATOR_FILL_PUBLISH_OFF",
    "Developer red arm of the cremator fuel drill's fill arm (the HOST): never set. The can the cremator's pour filled is "
    "published to no peer, so the client's copy keeps its old fuel and the drill must say FAIL (the client's can kept its old "
    "fuel).")
CFG_FLAG(cremator_fuel_join_off, "cremator_fuel_join_off", "dev", false, "VOTVCOOP_CREMATOR_FUEL_JOIN_OFF",
    "Developer red arm of the cremator fuel drill's join arm (the HOST): never set. The join snapshot of a cremator leaves out "
    "its valve and its nozzle (the fuel comes with the save), so a joiner's copy shows the machine shut and the drill must say "
    "FAIL (the joiner's copy differs from the host's).")
CFG_FLAG(cremator_burn_mark_off, "cremator_burn_mark_off", "dev", false, "VOTVCOOP_CREMATOR_BURN_MARK_OFF",
    "Developer red arm of the cremator fuel drill's burn arm (the HOST): never set. The burning machine's tick tells no client "
    "of the fuel it made, so the client's copy stays empty and the drill must say FAIL (the client's fuel did not rise).")
CFG_ENUM(cremator_fuel_drill, "cremator_fuel_drill", "dev", "off", "off|valve|fill|burn|join|cangate", "VOTVCOOP_CREMATOR_FUEL_DRILL",
    "Drill (BOTH peers, the same value; one client, a fresh host world): the cremator's fuel, valve and nozzle are the host's, and "
    "the can its pour fills is the host's record. The level's cremator is the host's nearest to its player; each verdict is "
    "'rig: VERDICT cremfuel PASS|FAIL|INVALID' at the answer the lane applies, a bound passing says INVALID. valve: the host "
    "writes the machine's fuel and tells it by its own updPour; the client's director walks it to the handle and its press of the "
    "valve (lookingAt_valve, then the press verb) is asked of the host; the host says FAIL (the valve press did not reach the "
    "host) when its valve is still shut, and the client says PASS when its copy shows the host's open valve. fill: the host "
    "spawns an empty gas can in the machine's trigger, opens the valve and shuts it once the can holds 3; the client says PASS "
    "when its copy of the can holds the host's number, FAIL (the client's can kept its old fuel) when it does not. burn: the host puts "
    "coal in the chamber at its rest height, shuts the door and pulls the lever, and logs the burn once a second; the burn ends when "
    "the chamber's burning list, which held the coals, is empty again, and the host's fuel is then told by the lane's mark on the list shrinking: the client says PASS "
    "when its copy holds the host's fuel, FAIL (the client's fuel did not rise with the host's burn) when it does not; INVALID, with "
    "the last sample, when the burn gave under 0.2 or did not end in 300 s (a coal's give is not known without a run). join (run it with the rig's rejoin; "
    "life 1 logs [CREMFUEL-DRILL] client join life 1 DONE): the host keeps the valve open with no fuel and no can, so nothing "
    "pours and only the connect snapshot can carry the valve, and the joiner says PASS when its copy shows the valve open at its "
    "world-ready. cangate: "
    "the host holds a can of 40; the client forges its record of it (not a drop's) claiming 0 and then 100; the host says PASS when "
    "its field keep took both records and its can still holds 40, FAIL (a forged record lowered the can) when a record's content lands, and the client "
    "says PASS when its copy is the host's again. Reds: cremator_valve_ask_off (valve, on the client), cremator_burn_mark_off (burn), "
    "cremator_fill_publish_off (fill), cremator_fuel_join_off (join) and item_contents_red=field_keep_off (cangate) on the host.")
