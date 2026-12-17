// coop/config/config_registry_rows_dev_death.inc -- the [dev] rows of the death drill (coop/dev/death_drill) and its two
// red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(death_drill, "death_drill", "dev", "off", "off|deadbit|gameover", "VOTVCOOP_DEATH_DRILL",
    "Drill (the host and client 1; `rig: VERDICT death`): a client's death as the others see it, and the revive after a "
    "game-over sequence. deadbit -- slot 1 dies by its own kill, which leaves its health: the host must read slot 1 "
    "dead before slot 1 is revived (FAIL when the revive comes first). gameover -- slot 1 stands in the open (seed its "
    "pose there), the host sets 08:00 and spawns the Bad Sun, and the sun kills slot 1 at health 10: after the revive "
    "a 3 m walk, and slot 1 judges that the sequence ran, the walk arrived and no game-over or black screen, no "
    "sequence and no pause is left.")
CFG_FLAG(pose_dead_bit_off, "pose_dead_bit_off", "dev", false, "VOTVCOOP_POSE_DEAD_BIT_OFF",
    "Developer red arm (the client) of the deadbit arm: this player's pose carries no dead bit, so the host reads its "
    "life by the health alone and a death that leaves the health is not seen (FAIL).")
CFG_FLAG(death_gameover_off, "death_gameover_off", "dev", false, "VOTVCOOP_DEATH_GAMEOVER_OFF",
    "Developer red arm (the client) of the gameover arm: the revive neither waits for a game-over sequence's own travel "
    "nor takes the sequence's screen down, so the player stands up behind it (FAIL at the walk's end).")
