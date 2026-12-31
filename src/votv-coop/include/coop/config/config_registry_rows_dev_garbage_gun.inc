// coop/config/config_registry_rows_dev_garbage_gun.inc -- the [dev] rows of the garbage gun lane
// (coop/props/garbage_gun_sync): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(garbage_gun_drill, "garbage_gun_drill", "dev", "off", "off|fire", "VOTVCOOP_GARBAGE_GUN_DRILL",
    "Drill (both peers, the same value): a client's garbage gun fires for everyone. fire: slot 1 takes a garbage gun into its "
    "hand and fires it twice by the gun's own left use; the host's verdict is 'rig: VERDICT ggun PASS|FAIL|INVALID': two "
    "clumps made by the host, none of the client's own, and two more clumps or piles on both peers. Reds: "
    "garbage_gun_own_birth (the client), garbage_gun_hand_blind (the host); both, set on both peers, fail steps birth and "
    "blind in one game. It MUTATES the world (trash is made). Lines "
    "tagged [GGUN-DRILL].")
CFG_FLAG(garbage_gun_own_birth, "garbage_gun_own_birth", "dev", false, "VOTVCOOP_GARBAGE_GUN_OWN_BIRTH",
    "Developer red arm of the garbage gun drill (the CLIENT): never set. The gun's clump is not refused on this peer, so a "
    "clump of its own stays beside the host's and the drill must say FAIL.")
CFG_FLAG(garbage_gun_hand_blind, "garbage_gun_hand_blind", "dev", false, "VOTVCOOP_GARBAGE_GUN_HAND_BLIND",
    "Developer red arm of the garbage gun drill (the HOST): never set. The host's judge sees an empty hand in every sender, "
    "so it refuses the shot and the drill must say FAIL.")
