// coop/config/config_registry_rows_dev_event_cue.inc -- the [dev] rows of the event cue drill: the drill and its red arms.
// Included by config_registry_rows_dev.inc after the sound relay rows, so each row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(event_cue_send_off, "event_cue_send_off", "dev", false, "VOTVCOOP_EVENT_CUE_SEND_OFF",
    "Developer red arm of the event cue drill: never set. A client counts the EventCue it receives and no lane takes it, "
    "as if the host's event lanes had sent nothing, so the state the cue was to set is not there.")
CFG_FLAG(event_refusal_off, "event_refusal_off", "dev", false, "VOTVCOOP_EVENT_REFUSAL_OFF",
    "Developer red arm of the event cue drill's refusal arms: never set. A client's event box, wanderer rolls and drop "
    "saucer calls run as the game wrote them instead of being refused.")
CFG_FLAG(photo_flash_ask_off, "photo_flash_ask_off", "dev", false, "VOTVCOOP_PHOTO_FLASH_ASK_OFF",
    "Developer red arm of the event cue drill's shutter_ask arm: never set; set on the CLIENT. The client's lane sends "
    "no PhotoFlashAsk for the photo its player took, so the drill says FAIL at the photo (no ask was sent).")
CFG_ENUM(story_trigger_drill, "story_trigger_drill", "dev", "off", "off|on|look", "VOTVCOOP_STORY_TRIGGER_DRILL",
    "Drill, the level's story triggers; set `on` on the host and ONE client, and VOTVCOOP_CAN_DIR on both. The host runs the "
    "blood skeleton, a stepper, the Rozital ship and the ship's sphere in turn, and the client's must do the same; the client's "
    "own stepper run between them must be refused. look -- on a later joiner with VOTVCOOP_CAN_DIR: logs what its world holds "
    "on the host's marker, judges nothing. Ends on 'rig: VERDICT story-trigger'. Red arms: event_cue_send_off, "
    "event_refusal_off and story_trigger_red on the client. It MUTATES the world.")
CFG_ENUM(story_trigger_red, "story_trigger_red", "dev", "off", "off|stepper|ship|attack", "VOTVCOOP_STORY_TRIGGER_RED",
    "Developer red arms of the story trigger drill, on the CLIENT: never set. The host's cue for the one leg runs nothing, so "
    "the drill must say FAIL at it: the stepper's walk, the ship's wind-up, the ship's attack.")
CFG_ENUM(event_cue_drill, "event_cue_drill", "dev", "off",
    "off|host_event|tower_ship|obelisk|borg|sirenpost|wanderer|ghost|ufo_show|saucer|wisp|trifo|box|wanderer_refuse|"
    "saucer_refuse|fridge|fridge_quiet|skeleton|chipper|shutter|shutter_ask|join|join_tower_ship|join_host_event|"
    "join_sirenpost|join_wanderer|join_borg|join_fridge|join_skeleton|join_chipper|saucer_tank|saucer_boar",
    "VOTVCOOP_EVENT_CUE_DRILL",
    "Drill, the host-only world events a client is shown through the EventCue lane; set on BOTH peers (one host, one "
    "client) with VOTVCOOP_CAN_DIR on both. Each arm: the host acts through the game's own call and the client must show "
    "the effect. host_event -- the vent knocker's event: the client's activeEvents rises. tower_ship, obelisk (spawned by the host as its event would), borg, "
    "ufo_show, saucer, ghost -- the tower's ship, the warning obelisk, the mothership's alpha, the peeping UFO's show, a "
    "drop saucer's deploy, the sheet ghost hidden: the client's copy is as the host's. sirenpost, wanderer -- the host moves "
    "the siren post, the booth: the copy stands there. wisp, trifo -- the super fog's Thunder Wisp, the signal screen's TriFO: one mirror on the client. "
    "fridge -- the host runs the basement fridge's startKnocking: the client's fridge has knocked. fridge_quiet -- the "
    "fridge's quiet knock, the host's knockamount spent at a volume and a pitch: the client's knock sound has them. "
    "skeleton -- the host runs the centre chair's trigger: a skeleton sits in the client's chair. chipper -- the host's "
    "chipper (the world's, or one spawned) runs chippingSnd(true): the client's copy's chip loop is active. shutter -- "
    "the host takes a photo with the flash: the client has played the shutter and spawned the flash. shutter_ask -- the "
    "client takes the photo and its lane asks the host: the host has played the shutter and spawned the flash. "
    "saucer_tank, saucer_boar -- the graystank event with combat on, off: the copy of its own saucer, the Firetank's, the "
    "boar's, is shown as the host's deploys. "
    "box, wanderer_refuse, "
    "saucer_refuse -- the client calls the event box, the ghost's teleport, a saucer's deploy: its lane must stop the body. "
    "join_<arm> and join -- with the rig's --rejoin, --rejoin-marker 'event-cue: JOIN LIFE1 DONE' and --rejoin-env "
    "VOTVCOOP_EVENT_CUE_DRILL_REJOIN=1: the host's state is shown to the rejoined client within its join (join_fridge: "
    "the host holds its knock run open; join_chipper: the host holds its chipper chipping). The host says "
    "'rig: VERDICT event-cue-<arm> PASS'; the client says FAIL when the cue arrived and its effect is not there, and either "
    "says INVALID when no event came within the bound. Red arms: event_cue_send_off on the client (every cue arm), "
    "event_refusal_off on the client (the refusal arms), photo_flash_ask_off on the client (shutter_ask). It MUTATES the "
    "world. Run it on a fresh host world.")
