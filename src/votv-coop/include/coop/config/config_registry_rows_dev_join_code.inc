// coop/config/config_registry_rows_dev_join_code.inc -- the [dev] rows of the join-by-code hand-off (coop/dev/join_code_handoff).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_STRING(join_code_handoff, "join_code_handoff", "dev", "", "VOTVCOOP_JOIN_CODE_HANDOFF", false,
    "Rig hand-off, on the HOST: a file path. Each time the master answers the host's create or re-create with a game code, "
    "the host writes that code to the path (a uniquely named temp file, then a rename, so the reader never sees half of it). "
    "Empty: the host writes nothing. The rig gives a fresh path per run, so no stale file is read. The code is not logged.")
CFG_ENUM(join_code_handoff_red, "join_code_handoff_red", "dev", "off", "off|wrong", "VOTVCOOP_JOIN_CODE_HANDOFF_RED",
    "Developer red arm of the join-by-code hand-off; never set; the HOST. wrong -- the host writes a code in the right shape "
    "that is not its own, so the joiner's code join must be answered 'no such code' and the drill must FAIL with MV-J35.")
CFG_STRING(join_code_file, "join_code_file", "dev", "", "VOTVCOOP_TEST_JOIN_CODE_FILE", false,
    "Rig hand-off, on the env CLIENT: a file path. When set, the client reads it once at its dial and joins through the "
    "session door JoinByCode instead of a direct or P2P dial, then says 'rig: VERDICT join-code PASS' at 'rig: READY "
    "joined', 'FAIL -- MV-J35' to 'MV-J38' when the server list refuses the code, 'FAIL -- MV-J34' when Online services "
    "are off, 'FAIL -- own-game' for the host's own code, 'FAIL -- password-asked' when the host wants a password, and "
    "'INVALID -- <why>' when the file is missing or holds no code, the server list does not answer, the dial is "
    "refused, the link ends or the join is cancelled before it joined. Empty: the client dials as before.")
