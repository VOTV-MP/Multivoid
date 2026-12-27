// coop/config/config_registry_rows_dev_sleep_events.inc -- the [dev] rows of the sleep events lane: its drill and its red
// arms. Included by config_registry_rows_dev.inc after the sleep lane's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(sleep_events_drill, "sleep_events_drill", "dev", "off", "off|wake|dream|two|alone",
    "VOTVCOOP_SLEEP_EVENTS_DRILL",
    "Drill (every peer), the eventer's sleep events (coop/dev/sleep_events_drill.h). wake (host and one guest): a bed event "
    "stands before the guest joins; the guest's copy is refused, a death owes no wake, a wake runs the event, the slept-in "
    "bed follows on both screens, a rest in no bed moves none, and the host's own wake moves its bed on both. dream (host "
    "and one guest): a dreamer stands before the join; the replay tells it, the host's dreaming it ends it, a claim sent "
    "awake is refused and the guest dreams it. two (host and two guests): a treehouse sleep; a leave asleep uses it up for "
    "nobody, one waker does, once. alone (a host with no guest): the host lives a bed event. The host says "
    "'rig: VERDICT sleepev PASS|FAIL|INVALID'. It MUTATES the world.")
CFG_FLAG(sleep_events_off, "sleep_events_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_OFF",
    "Developer red of the sleep events drill (the host): a client's wake runs no bed or treehouse event, and no client is "
    "told of the host's dreamer. The wake arm fails at its wake.")
CFG_FLAG(sleep_events_copy_on, "sleep_events_copy_on", "dev", false, "VOTVCOOP_SLEEP_EVENTS_COPY_ON",
    "Developer red of the wake arm (the client): its game bears the sleep events' actors of its own, so the join keeps "
    "a copy of them.")
CFG_FLAG(sleep_events_life_off, "sleep_events_life_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_LIFE_OFF",
    "Developer red of the wake arm (the client): its rest report always says alive and its pose keeps the health of a dead "
    "player, so a death is owed a wake.")
CFG_FLAG(sleep_events_publish_off, "sleep_events_publish_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_PUBLISH_OFF",
    "Developer red of the wake arm (the host): a bed moved for a client is not streamed, so only the host sees it move.")
CFG_FLAG(sleep_events_near_off, "sleep_events_near_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_NEAR_OFF",
    "Developer red of the wake arm (the host): the bed nearest the client's body is moved, whatever it slept in, so a rest "
    "in no bed moves one.")
CFG_FLAG(sleep_events_woken_off, "sleep_events_woken_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_WOKEN_OFF",
    "Developer red of the wake arm (the host): the bed the host's own wake moved is not streamed.")
CFG_FLAG(sleep_events_join_off, "sleep_events_join_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_JOIN_OFF",
    "Developer red of the dream arm (the host): a joiner's world-ready replay sends no dreamer, so a dreamer that stood "
    "before the join is never told to it.")
CFG_FLAG(sleep_events_gone_off, "sleep_events_gone_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_GONE_OFF",
    "Developer red of the dream arm (the host): a dreamer's state equal to the last one broadcast is not sent, so the end "
    "of a dreamer a joiner was told of is never told to it.")
CFG_FLAG(sleep_events_judge_off, "sleep_events_judge_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_JUDGE_OFF",
    "Developer red of the dream arm (the host): a client's claim of the dream is taken unjudged, awake or not, and the "
    "host's dreamer ends.")
CFG_FLAG(sleep_events_leave_off, "sleep_events_leave_off", "dev", false, "VOTVCOOP_SLEEP_EVENTS_LEAVE_OFF",
    "Developer red of the two arm (the host): a leaver's rest report stays alive, so its leaving reads as a wake.")
