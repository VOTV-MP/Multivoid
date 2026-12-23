// coop/dev/radio_rule_drill.h -- [dev] DOES THE SERVER RULE voice.radio_reach_all HOLD, AGAINST A CLIENT AND THE HOST THAT IGNORE IT?
//
// Three games with `radio_rule_drill` on: the host (H, the walker and the judge), client A in slot 1 (the speaker) and client B in
// slot 2 (a second listener, who hears what the host relays). The host's run carries voice.radio_reach_all=0 before the launch, the
// saved value. Each leg is one burst of 50 frames on the radio key, judged by the counts of the frames that arrive, by mode, at the
// burst's stop marker or the first wrong frame; H alone says `rig: VERDICT radio-rule PASS|FAIL|INVALID` and the first FAIL ends the
// run. The legs: near (inside the range, a normal voice), far (H walked beyond the range), a client that marks against the rule, the
// host that marks against it, and the rule turned on again (a radio is heard, so the judge can see one). Reds, row radio_rule_red:
// keep (the relay leaves the mark), mark (the speaker's capture ignores the rule), seed (the host never writes the relay at the
// session's start).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::radio_rule_drill {

// Once, from the harness at boot, before any session: reads the drill's row and opens the marker door.
void Install();

// Once per pump frame tail. One compare when the row is off.
void Tick(coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's script, `joined` a client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::radio_rule_drill
