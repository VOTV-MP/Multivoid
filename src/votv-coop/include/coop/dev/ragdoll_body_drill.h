// coop/dev/ragdoll_body_drill.h -- drill: how a viewer shows a fallen peer (ini ragdoll_drill, both peers; the arms and the ten red
// knobs are the rows' texts in config_registry_rows_dev_ragdoll_drill.inc). One `rig: VERDICT ragdoll-drill` line ends an arm: PASS by
// the host, FAIL by the peer that decides it at its event, INVALID for a bound. The peers pace each other with drill_marker words.
// The cost arm is the host's alone (its client idles): it measures the frame time of 14 risen bodies, no word crosses.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ragdoll_body_drill {

// From the harness's boot: the cost arm asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// A rig milestone this peer reached (rig_ready.h): the join arms start their lying peer at `hosting` and `joined`.
void OnMilestone(const char* milestone);

// The session ended: back to the first step, the auto get-up given back.
void OnDisconnect();

}  // namespace coop::dev::ragdoll_body_drill
