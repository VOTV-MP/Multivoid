// coop/dev/guest_act_sound_drill.h -- [dev] the two-game drill of what the host hears of an act it runs for a guest
// (coop/world/sound_relay's RunForOther), the row guest_act_sound_drill on the host and client 1. The host leads and says
// 'rig: VERDICT guest-act-sound PASS|FAIL|INVALID'. The guest is stood at a cargo lift, a cremator and an ATV in turn and uses
// each on its own copy, through the game's own function: the button, the lever, and a wheel's bolt with the wrench in hand.
// Before each act the guest waits for its own copy to be at rest: there, its state readable, a cremator's door shut.
// Each step: the host's copy changed, the act's sounds were played at the device, and none of that device's 2D sounds reached
// the host's ear. The drill counts plays; it does not listen.
// Reds (guest_act_sound_red, the host): lift, lever, bolt.

#pragma once

#include <windows.h>

namespace coop::dev::guest_act_sound_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::guest_act_sound_drill
