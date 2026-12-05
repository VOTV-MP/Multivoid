// coop/config/config_registry_rows_dev_wire.inc -- the [dev] rows of the wire lane (coop/props/wire_sync): its drill and
// one red arm per mechanism. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(wire_drill, "wire_drill", "dev", "off", "off|draw|cut|spark|button|switch|join|forged", "VOTVCOOP_WIRE_DRILL",
    "Drill (the host and client 1 the same value; three players, client 2 joining after slot 1; VOTVCOOP_CAN_DIR): a wire, its "
    "circuit and its parts are the host's. The host drops a wire battery, bulbs, a button and a switch in front of itself and "
    "wires them by the wire tool's own attach calls; every verdict is 'rig: VERDICT wire-<arm> PASS|FAIL|INVALID', decided at "
    "the host's judgement or at the host's marker behind its own words, a bound passing saying INVALID. draw: client 1 draws a "
    "wire from the battery to a bulb by the same calls; its copy is taken down and asked, the host makes it, and client 1 must "
    "hold the host's wire and see the bulb lit. cut: client 1 cuts the host's lit wire; its copy stays until the host's cut, and "
    "the bulb goes out. spark: client 1 takes a spark, aims at a bulb, sparks it once, holds it, and lets go: the host runs each "
    "and the bulb is lit while held and dark after. button: client 1 presses a button wired to a bulb: the host runs it and the "
    "bulb lights. switch: client 1 flips a switch between the battery and a bulb: refused on its copy, the host flips it, the "
    "copy follows and the bulb lights. join (client 2 also VOTVCOOP_WIRE_DRILL=join): the host lights a bulb, flips a switch on "
    "and draws a wire before client 2's world is ready; client 2 must show all three at the host's marker. forged: client 1 sends "
    "asks the judge must refuse (a press of a bulb, a flip of a far switch, a spark with no spark in hand, a mode out of range, "
    "a wire's end of no kind, a cut of no wire); each reason is counted and nothing runs. Reds: wire_draw_ask_off, "
    "wire_cut_ask_off, wire_spark_ask_off, wire_button_ask_off, wire_switch_ask_off (client 1), wire_switch_state_off, "
    "wire_power_off (draw), wire_join_off, wire_judge_off (the host).")
CFG_FLAG(wire_draw_ask_off, "wire_draw_ask_off", "dev", false, "VOTVCOOP_WIRE_DRAW_ASK_OFF",
    "Developer red arm of the wire drill's draw arm (the CLIENT): never set. A drawn wire is taken down and not asked, so the "
    "host makes none and the drill must say FAIL (the drawn wire did not reach the host).")
CFG_FLAG(wire_cut_ask_off, "wire_cut_ask_off", "dev", false, "VOTVCOOP_WIRE_CUT_ASK_OFF",
    "Developer red arm of the wire drill's cut arm (the CLIENT): never set. A cut runs on the client's copy alone and asks "
    "nothing, so the host's wire stays and the drill must say FAIL.")
CFG_FLAG(wire_spark_ask_off, "wire_spark_ask_off", "dev", false, "VOTVCOOP_WIRE_SPARK_ASK_OFF",
    "Developer red arm of the wire drill's spark arm (the CLIENT): never set. A spark and a held spark ask nothing, so the "
    "host's circuit never runs them and the drill must say FAIL.")
CFG_FLAG(wire_button_ask_off, "wire_button_ask_off", "dev", false, "VOTVCOOP_WIRE_BUTTON_ASK_OFF",
    "Developer red arm of the wire drill's button arm (the CLIENT): never set. A button press runs on the client's copy and "
    "asks nothing, so the host never runs it and the drill must say FAIL.")
CFG_FLAG(wire_switch_ask_off, "wire_switch_ask_off", "dev", false, "VOTVCOOP_WIRE_SWITCH_ASK_OFF",
    "Developer red arm of the wire drill's switch arm (the CLIENT): never set. A switch flip runs on the client's copy and "
    "asks nothing, so the host's switch stays off and the drill must say FAIL.")
CFG_FLAG(wire_switch_state_off, "wire_switch_state_off", "dev", false, "VOTVCOOP_WIRE_SWITCH_STATE_OFF",
    "Developer red arm of the wire drill's switch arm (the HOST): never set. A switch's flip is sent to no peer, so the "
    "client's refused copy stays off and the drill must say FAIL.")
CFG_FLAG(wire_power_off, "wire_power_off", "dev", false, "VOTVCOOP_WIRE_POWER_OFF",
    "Developer red arm of the wire drill's draw arm (the HOST): never set. The parts the host's circuits light are sent to "
    "no peer, so the client's bulb stays dark and the drill must say FAIL.")
CFG_FLAG(wire_join_off, "wire_join_off", "dev", false, "VOTVCOOP_WIRE_JOIN_OFF",
    "Developer red arm of the wire drill's join arm (the HOST): never set. A joiner is told no wire, part or switch at its "
    "world-ready, so its bulb stays dark and its switch off and the drill must say FAIL.")
CFG_FLAG(wire_judge_off, "wire_judge_off", "dev", false, "VOTVCOOP_WIRE_JUDGE_OFF",
    "Developer red arm of the wire drill's forged arm (the HOST): never set. The judge checks no reach, no kind and no "
    "spark in the hand, so a forged flip of a far switch runs and the drill must say FAIL.")

CFG_ENUM(wire_parts_drill, "wire_parts_drill", "dev", "off", "off|parts|gun|beam|join", "VOTVCOOP_WIRE_PARTS_DRILL",
    "Drill (the host and client 1 the same value; three players, client 2 joining after slot 1; VOTVCOOP_CAN_DIR): a wire "
    "piston, motor, gun and teleport beam reach every player. The host drops the arm's parts and a wire battery in front of "
    "itself and wires them by the wire tool's own calls; every verdict is 'rig: VERDICT wire-parts-<arm> PASS|FAIL|INVALID', "
    "read by a client at the host's marker behind the host's words, a bound passing saying INVALID. parts: the host powers a "
    "piston and a motor; client 1's copies must run (`active`) and its piston slide out. gun: the host powers a wire gun; its "
    "shot must be caught as a world actor and client 1 hold its mirror. beam: client 1 walks onto a beam linked to a far one, "
    "which the host then powers; the host's beam moves client 1's body, and client 1 must stand at the far beam. join (client "
    "2 also VOTVCOOP_WIRE_PARTS_DRILL=join): the host powers a piston before client 2's world is ready; client 2's copy must "
    "run. Reds: wire_parts_replay_off (client 1), wire_gun_mirror_off, wire_tp_order_off, wire_join_off (the host).")
CFG_FLAG(wire_parts_replay_off, "wire_parts_replay_off", "dev", false, "VOTVCOOP_WIRE_PARTS_REPLAY_OFF",
    "Developer red arm of the wire parts drill's parts arm (the CLIENT): never set. A piston or motor the host says is on is "
    "not run on this copy, so it stays still and the drill must say FAIL.")
CFG_FLAG(wire_gun_mirror_off, "wire_gun_mirror_off", "dev", false, "VOTVCOOP_WIRE_GUN_MIRROR_OFF",
    "Developer red arm of the wire parts drill's gun arm (the HOST): never set. The wire gun's row is left out of the spawn "
    "catch, so its shots are no world actors and the drill must say FAIL.")
CFG_FLAG(wire_tp_order_off, "wire_tp_order_off", "dev", false, "VOTVCOOP_WIRE_TP_ORDER_OFF",
    "Developer red arm of the wire parts drill's beam arm (the HOST): never set. A beam's teleport of a client's body is "
    "refused and ordered to no one, so the client stays on the first beam and the drill must say FAIL.")
