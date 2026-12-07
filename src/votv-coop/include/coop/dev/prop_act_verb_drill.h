// coop/dev/prop_act_verb_drill.h -- [dev] the treasure chest's and the bee box's verbs and state on prop_act (`[dev]
// prop_act_verb_drill=chest|hive|race|far|census|join|nest|dodec|rune|crate|hiveown` on every peer; VOTVCOOP_PROP_ACT_VERB_DRILL; the host and
// BOTH clients, run with the rig's --observer, the join arm with --rejoin; the nest, dodec, rune and crate arms need the asker alone). The
// host spawns a chest and a bee box ahead of its player; the first client (the asker) is walked to them by the director and runs
// the game's own verb; the second (the witness) is the copy whose state is judged. The nest, dodec and rune arms spawn one prop of
// the state-only and host-run families, and the asker judges its own copy at the host's words; the crate arm (the arir crate's alarm,
// prop_act_verb_drill_crate.cpp) judges the asker's own user leg, the host's alarm and the copy's cue. Each arm says
// `rig: VERDICT actverb-<arm> PASS|FAIL|INVALID` and has a red (prop_act_hostrun_pre_off, prop_act_commit_off,
// prop_act_grant_twice, prop_act_reach_off, prop_act_state_off, prop_act_snapshot_off, prop_act_client_writers_on,
// prop_act_hive_swarm_off); the arms are
// told in the row prop_act_verb_drill's text. A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prop_act_verb_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the walks are cancelled and the steps start over (a host that finished its legs keeps the props for a joiner).
void OnDisconnect();

}  // namespace coop::dev::prop_act_verb_drill
