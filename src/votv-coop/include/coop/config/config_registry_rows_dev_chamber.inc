// coop/config/config_registry_rows_dev_chamber.inc -- the [dev] rows of the teleport chamber's event
// (coop/world/event_box_authority): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(chamber_refuse_off, "chamber_refuse_off", "dev", false, "VOTVCOOP_CHAMBER_REFUSE_OFF",
    "Developer red arm of the chamber drill (slot 1): never set. A client's teleport chamber trigger makes a chamber of its "
    "own beside the host's, as before, and the drill must say FAIL (coop/world/event_box_authority).")
CFG_ENUM(chamber_drill, "chamber_drill", "dev", "off", "off|run", "VOTVCOOP_CHAMBER_DRILL",
    "Drill (the host and slot 1): the teleport chamber's event makes one chamber, the host's. Each runs its own trigger, as "
    "its own event box does; 43 s on the chamber is made and the flash shown. The host says `rig: VERDICT chamber "
    "PASS|FAIL|INVALID`: PASS when slot 1 saw the show and holds one chamber and one gravity gun; a bound says INVALID. Red "
    "chamber_refuse_off. Lines tagged [CHAMBER-DRILL].")
