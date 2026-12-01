// coop/dev/event_cue_drill.h -- [dev] the host-only world events' drill (row event_cue_drill, on the host and one client,
// with VOTVCOOP_CAN_DIR). Each arm is one event of the EventCue lane: the host acts through the game's own call or event,
// the client waits for the cue (its id, with the value the host's act makes), then reads the state the cue was to set.
// The host says PASS (`rig: VERDICT event-cue-<arm> PASS`); the client says FAIL when the cue arrived and the effect is
// not there. A cue that never arrives is INVALID after the bound, never FAIL. Reds: event_cue_send_off (a client counts
// every cue and no lane takes it) and event_refusal_off (a client's refused calls run). Arms: host_event, tower_ship,
// obelisk, borg, sirenpost, wanderer, ghost, ufo_show, saucer (cues 104, 106, 107, 115, 125, 127-129, 113, 114), wisp
// (the Thunder Wisp's mirror) and trifo (the TriFO's), scout (cue 109), the refusals box, wanderer_refuse and saucer_refuse, and join_<arm>
// (--rejoin: the rejoined client is shown the host's state within its join). Arms in event_cue_drill_arms.cpp.
// Not driven: the drop saucers' join list (116), the log's vanish (130), the Duende, Body
// and Mimic rolls, the client's refusals in spawn_authority's table (no red there).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::event_cue_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::event_cue_drill
