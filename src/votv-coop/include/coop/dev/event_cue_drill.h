// coop/dev/event_cue_drill.h -- [dev] the host-only world events' drill (row event_cue_drill, on the host and one client,
// with VOTVCOOP_CAN_DIR). Each arm is one event of the EventCue lane: the host acts through the game's own call, the
// client waits for the cue (its id, carrying the value the host's act makes), then reads the state the cue was to set.
// The host says PASS (`rig: VERDICT event-cue-<arm> PASS`); the client says FAIL when the cue arrived and the effect is
// not there. A cue that never arrives is INVALID after the bound, never FAIL. Red event_cue_send_off: a client counts
// every cue and no lane takes it. Arms: host_event (104: the client's activeEvents rises), arir_rep (105), tower_ship
// (106), obelisk (107), borg (115: the copy at the host's alpha), sirenpost (125) and wanderer (129: the copy at the
// host's moved place), join (--rejoin: the rejoined client is shown the tower's ship raised before it came).
// Not driven, each needing a state no call here makes: the scouts' pin (109), the peeping UFO and the drop saucers
// (113, 114, 116) and the event box (no cue).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::event_cue_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::event_cue_drill
