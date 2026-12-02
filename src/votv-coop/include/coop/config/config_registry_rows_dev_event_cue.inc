// coop/config/config_registry_rows_dev_event_cue.inc -- the [dev] rows of the event cue drill: the drill and its red arms.
// Included by config_registry_rows_dev.inc after the sound relay rows, so each row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(event_cue_send_off, "event_cue_send_off", "dev", false, "VOTVCOOP_EVENT_CUE_SEND_OFF",
    "Developer red arm of the event cue drill: never set. A client counts the EventCue it receives and no lane takes it, "
    "as if the host's event lanes had sent nothing, so the state the cue was to set is not there.")
CFG_FLAG(event_refusal_off, "event_refusal_off", "dev", false, "VOTVCOOP_EVENT_REFUSAL_OFF",
    "Developer red arm of the event cue drill's refusal arms: never set. A client's event box, wanderer rolls and drop "
    "saucer calls run as the game wrote them instead of being refused.")
CFG_ENUM(event_cue_drill, "event_cue_drill", "dev", "off",
    "off|host_event|tower_ship|obelisk|borg|sirenpost|wanderer|ghost|ufo_show|saucer|wisp|trifo|scout|box|wanderer_refuse|"
    "saucer_refuse|join|join_tower_ship|join_host_event|join_sirenpost|join_wanderer|join_borg", "VOTVCOOP_EVENT_CUE_DRILL",
    "Drill, the host-only world events a client is shown through the EventCue lane; set on BOTH peers (one host, one "
    "client) with VOTVCOOP_CAN_DIR on both. Each arm: the host acts through the game's own call and the client must show "
    "the effect. host_event -- the vent knocker's event: the client's activeEvents rises. tower_ship, obelisk (spawned by the host as its event would), borg, "
    "ufo_show, saucer, ghost -- the tower's ship, the warning obelisk, the mothership's alpha, the peeping UFO's show, a "
    "drop saucer's deploy, the sheet ghost hidden: the client's copy is as the host's. sirenpost, wanderer -- the host moves "
    "the siren post, the booth: the copy stands there. wisp, trifo -- the super fog's Thunder Wisp, the signal screen's TriFO: one mirror on the client. "
    "scout -- the host stands at the base bed, hostile balls chase by client 1's player and pin it: the client's body animation runs. box, wanderer_refuse, "
    "saucer_refuse -- the client calls the event box, the ghost's teleport, a saucer's deploy: its lane must stop the body. "
    "join_<arm> and join -- with the rig's --rejoin, --rejoin-marker 'event-cue: JOIN LIFE1 DONE' and --rejoin-env "
    "VOTVCOOP_EVENT_CUE_DRILL_REJOIN=1: the host's state is shown to the rejoined client within its join. The host says "
    "'rig: VERDICT event-cue-<arm> PASS'; the client says FAIL when the cue arrived and its effect is not there, and either "
    "says INVALID when no event came within the bound. Red arms: event_cue_send_off on the client (every cue arm), "
    "event_refusal_off on the client (the refusal arms). It MUTATES the world. Run it on a fresh host world.")
