// coop/config/config_registry_rows_dev_laser.inc -- the [dev] rows of the angry bunny's lasers (coop/creatures/creature_hit):
// their drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(laser_hit_off, "laser_hit_off", "dev", false, "VOTVCOOP_LASER_HIT_OFF",
    "Developer red arm of the laser drill (the HOST): never set. A laser's hit on a client's puppet is not delivered, as "
    "before, so the angry bunny's lasers hurt no client and the drill must say FAIL (coop/creatures/creature_hit).")
CFG_ENUM(laser_drill, "laser_drill", "dev", "off", "off|run", "VOTVCOOP_LASER_DRILL",
    "Drill (BOTH peers): the angry bunny's lasers hurt the client it hunts. The host spawns an angry bunny 8 m past slot 1 "
    "and 3 m up, has it hunt slot 1 for 30 s, and ends it; slot 1 counts the hits the host delivered to it. The host says "
    "`rig: VERDICT laser PASS|FAIL|INVALID`: PASS when slot 1 was hit; a bound passing says INVALID. Red laser_hit_off. "
    "Lines tagged [LASER-DRILL].")
