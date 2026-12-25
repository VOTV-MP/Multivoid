// coop/config/config_registry_rows_dev_away.inc -- the [dev] row of the away mark's drill, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(away_drill, "away_drill", "dev", "off", "off|on", "VOTVCOOP_AWAY_DRILL",
    "Drill (BOTH peers, two players on one launch, both game windows behind other windows; coop/dev/away_drill.h): the away "
    "mark. The guest's state is driven by the game's own pause menu (a posted Escape), a minimised window and dev seams that "
    "stand in for what Windows answers; the host reads the mark on the guest's plate, and the guest reads the host's. Both "
    "peers say a failure; the host says `rig: VERDICT away PASS` once every step and the reds in the same launch held. A "
    "game window found in front while the drill asks Windows about it, or a plate style without the mark, is INVALID.")
