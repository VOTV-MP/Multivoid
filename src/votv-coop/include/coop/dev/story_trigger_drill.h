// coop/dev/story_trigger_drill.h -- [dev] the story triggers' drill (row story_trigger_drill; coop/world/story_trigger_sync).
//
// Set `on` on the host and ONE client, with VOTVCOOP_CAN_DIR on both. In turn: the host runs the blood skeleton's trigger
// and the client must have its blood; the client runs a stepper of its own and it must not walk; the host runs that
// stepper and the client's must walk; the host runs the Rozital ship and the client's must wind up; the host's player
// enters its sphere and the client's must vanish. Each leg is read on the host's marker behind its cue (coop/dev/drill_marker).
// `look`, on a later joiner with VOTVCOOP_CAN_DIR, logs what its world holds and judges nothing.
// Reds: event_cue_send_off on the client (no cue is taken), event_refusal_off on the client (its own stepper walks).
// Ends on `rig: VERDICT story-trigger PASS|FAIL|INVALID`. It MUTATES the world: run it on a fresh host world.
#pragma once

#include <windows.h>

namespace coop::dev::story_trigger_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::story_trigger_drill
