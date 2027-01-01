// coop/config/config_registry_rows_dev_madness.inc -- the [dev] rows of the madness event's drill (coop/dev/madness_drill.h)
// and its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(madness_drill, "madness_drill", "dev", "off", "off|play|join|return|shots", "VOTVCOOP_MADNESS_DRILL",
    "Drill of the madness combat event (the host and client 1; `rig: VERDICT madness`). play -- the event begins, gives its "
    "guns, sends a grunt at each of two players 300 m apart, counts a kill and ends, on both games. join -- a guest that "
    "comes into it has its track, kills and guns. return -- a guest that leaves with a gun in the hand and comes back "
    "gets no second set (the rig relaunches it). shots -- a guest shoots the host's grunts by the fire key; a gun "
    "passes on a hit seen, its shot accepted by the host and none refused, the grunt ended and the count up. It "
    "MUTATES the world.")
CFG_ENUM(madness_red, "madness_red", "dev", "off", "off|start|guns|served|score|end|join|copy|again|count|rule", "VOTVCOOP_MADNESS_RED",
    "Developer red arm of the madness event's drill (FAIL). On the host: start, score, end -- that word is not sent; guns -- "
    "a guest gets none; served -- the grunts are the host's alone; join (the join arm) -- a joiner is told nothing; again -- "
    "a returning guest is given a second set; count (the shots arm) -- the stood grunt is not counted; rule (the "
    "shots arm) -- the host judges a guest's shot by the gamemode's gun gate alone. On the guest: copy -- its "
    "copy's own guns are born.")
