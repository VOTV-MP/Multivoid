// coop/config/config_registry_rows_dev_event_cue.inc -- the [dev] rows of the event cue drill: the drill and its red arm.
// Included by config_registry_rows_dev.inc after the sound relay rows, so each row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(event_cue_send_off, "event_cue_send_off", "dev", false, "VOTVCOOP_EVENT_CUE_SEND_OFF",
    "Developer red arm of the event cue drill: never set. A client counts the EventCue it receives and no lane takes it, "
    "as if the host's event lanes had sent nothing, so the state the cue was to set is not there.")
CFG_ENUM(event_cue_drill, "event_cue_drill", "dev", "off",
    "off|host_event|arir_rep|tower_ship|obelisk|borg|sirenpost|wanderer|join", "VOTVCOOP_EVENT_CUE_DRILL",
    "Drill, the host-only world events a client is shown through the EventCue lane; set on BOTH peers (one host, one "
    "client) with VOTVCOOP_CAN_DIR on both. Each arm: the host acts through the game's own call and the client must show "
    "the effect. host_event -- the vent knocker's event: the client's activeEvents count rises. arir_rep -- the host's "
    "Ariral reputation moves: the client's save slot holds the host's value. tower_ship -- the radio tower's Ariral ship "
    "appears: the client's copy is shown. obelisk -- the warning obelisk's event: the client has an obelisk. borg -- the "
    "Rozital mothership's event: the client's copy stands at the host's alpha. sirenpost, wanderer -- the host moves the "
    "siren post, the telephone booth: the client's copy stands there. join -- with the rig's --rejoin, "
    "--rejoin-marker 'event-cue: JOIN LIFE1 DONE' and --rejoin-env VOTVCOOP_EVENT_CUE_DRILL_REJOIN=1: the host raises "
    "the tower's ship, the client leaves, and the rejoined client must be shown it within its join. The host says 'rig: "
    "VERDICT event-cue-<arm> PASS'; the client says FAIL when the cue arrived and its effect is not there, and either "
    "says INVALID when no event came within the bound. Red arm: event_cue_send_off on the client. Not driven: the scouts' "
    "pin (cue 109, a hostile ball is needed at a client's player), the peeping UFO and the drop saucers (113, 114, 116, a "
    "player in their box), the event box (no cue). It MUTATES the world. Run it on a fresh host world.")
