// coop/dev/crate_measure.h -- [dev] a measure of the arir crate's alarm run alone (`[dev] crate_measure=host|client|userleg` on every peer;
// VOTVCOOP_CRATE_MEASURE; the host and the first client). The host spawns `prop_arirContainer_v2_C` 3 m before its player. host: once
// the client's copy is bound, the host calls the crate's ubergraph at the alarm leg's entry (1955) on its own copy and logs what that
// run does: the `alarm` field, the actors born, the alarm cue, the host's control rotation and the entry that puts the alarm off.
// client: the first client is walked to its copy by the director and presses the game's own `actionOptionIndex`, and logs the
// entries its copy's ubergraph runs, its own control rotation and what its copy births. userleg: the same press, but the script
// gate cancels the crate's graph at the verb's entry (2269) and the client then calls entry 2216 (the presser's leg) on its copy alone.
// It judges nothing: the run ends at the host's or the client's MEASURED line, and only a run that cannot be made says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::crate_measure {

// Per frame. A latched read when the measure is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps and the words start over.
void OnDisconnect();

}  // namespace coop::dev::crate_measure
