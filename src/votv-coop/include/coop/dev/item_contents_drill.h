// coop/dev/item_contents_drill.h -- [dev] the item-contents drill: what the host counts of the items a client owns, judged against
// what the client says. item_contents_drill=<arm> on BOTH peers, VOTVCOOP_CAN_DIR on both, a fresh host world (it MUTATES it).
// held, amend and join run the legs before them; the other arms are one scenario each: carried (a carried big can's copy falls by
// the pour and a forged record of it leaves the host's copy alone), forgekey (a hand record naming a made-up key is paid nothing), handover (a drop
// ends the count and the next take counts the host's copy afresh), dropforge (a forged can dropped leaves the host's copy alone), dropstale (so does a stale lower one),
// squat (a profile naming a live world can seeds nothing), firstjoin (a claim past the class maximum is counted at the maximum),
// refile (a can put away and taken out keeps its key and its forged pour is paid from the count), firstpour (a can with a key the host never saw, written into
// the hold and poured at once, is held for the profile that claims it and paid).
// The host says `rig: VERDICT item-contents PASS|FAIL|INVALID`, decided at its own event; a bound passing says INVALID.
// `item-contents: DONE on client` is the amend arm's rejoin cue. Each arm has its own red, an item_contents_red token (the config
// row of item_contents_drill names them).

#pragma once

#include <windows.h>

namespace coop::dev::item_contents_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::item_contents_drill
