// coop/config/config_registry_rows_dev_guest_acts.inc -- the [dev] rows of the guest's acts drill
// (coop/dev/guest_acts_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(guest_acts_drill, "guest_acts_drill", "dev", "off", "off|ways", "VOTVCOOP_GUEST_ACTS_DRILL",
    "The guest's acts drill (coop/dev/guest_acts_drill.h), host and slot 1. ways: the guest takes the drone's sack off and "
    "carries it back, breaks a radiation barrel and hits an unbreakable container, plants a mushroom seed in a hole, lets "
    "a drive fall on a drive box and holds the box under another; the verdict is guest-acts.")
CFG_ENUM(guest_acts_red, "guest_acts_red", "dev", "off", "off|sack|ghost|break|hole|touch", "VOTVCOOP_GUEST_ACTS_RED",
    "Red arms of the guest's acts drill (coop/dev/guest_acts_red.h), never set in play. sack (host): a guest's take-off "
    "of the drone's sack is not run. ghost (client): the drone sack's takenByDrone is not written before this copy is "
    "destroyed, so the copy's own end spawns a new one. break (client): only a container's lethal hit is asked of the host. "
    "hole (host): a farm plant used on a dug hole is refused. "
    "touch (client): a device takes by touch nothing the host streams, the box in the guest's own hand included.")
