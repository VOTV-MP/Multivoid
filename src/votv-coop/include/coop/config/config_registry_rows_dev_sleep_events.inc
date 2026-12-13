// coop/config/config_registry_rows_dev_sleep_events.inc -- the [dev] rows of the sleep events lane: its drill and its red
// arms. Included by config_registry_rows_dev.inc after the sleep lane's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(sleep_events_drill, "sleep_events_drill", "dev", "off", "off|bed|treehouse|dream|join|forged",
    "VOTVCOOP_SLEEP_EVENTS_DRILL",
    "Drill (every peer), the eventer's sleep events for a client (coop/dev/sleep_events_drill.h). bed and treehouse: the "
    "host stands the wake event, slot 1 sleeps and wakes, and its body must land at the event's place. dream: the host "
    "stands a dreambase dreamer and slot 1's certain nightmare must be its dream, the host's dreamer ending. join: the "
    "same with the dreamer standing before slot 1 joins. forged: slot 1 claims the dream while awake and the host must "
    "refuse it. The host says 'rig: VERDICT sleepev PASS|FAIL|INVALID'. It MUTATES the world.")
CFG_FLAG(sleep_events_off, "sleep_events_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_OFF",
    "Developer red of the sleep events drill (every peer): the eventer's sleep events answer the host's player alone, as "
    "before: a client's wake runs no bed or treehouse event, and no client is told of the host's dreamer.")
CFG_FLAG(sleep_events_join_off, "sleep_events_join_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_JOIN_OFF",
    "Developer red of the sleep events drill's join arm (the host): a joiner's world-ready replay sends no dreamer, so a "
    "dreamer that stood before the join is never told to it.")
CFG_FLAG(sleep_events_judge_off, "sleep_events_judge_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_JUDGE_OFF",
    "Developer red of the sleep events drill's forged arm (the host): a client's claim of the dream is taken unjudged, "
    "awake or not, and the host's dreamer ends.")
