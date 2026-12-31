// coop/config/config_registry_rows_dev_wire.inc -- the [dev] rows of the wires' drill (coop/dev/wire_drill.h) and its
// red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(wire_drill, "wire_drill", "dev", "off", "off|play|join", "VOTVCOOP_WIRE_DRILL",
    "Drill of the wires (the host and client 1; `rig: VERDICT wire`). play -- a wire the guest draws is the host's on both "
    "games, so is one the host draws and one the guest draws from another wire's end; the guest's cut and the host's cut "
    "each take the wire from both; asks out of reach or of no wire are refused. join -- a wire cut and a wire drawn while "
    "the guest loads are both right on its game, and so is one drawn from the cut wire's end. It MUTATES the world.")
CFG_STRING(wire_red, "wire_red", "dev", "off", "VOTVCOOP_WIRE_RED", false,
    "Developer red arms of the wires' drill (FAIL), off or words parted by `+`, set on both peers. "
    "On the guest: ask -- its drawn wire is not asked of the host; cut -- its "
    "cut runs on its copy alone; hand -- it draws with an empty hand, which the host refuses. On the host: told -- a made "
    "wire is not sent; judge -- the reach is not checked; join (the join arm) -- a joiner is told nothing; unchain (the "
    "join arm) -- a cut wire's rows are not rewritten.")
