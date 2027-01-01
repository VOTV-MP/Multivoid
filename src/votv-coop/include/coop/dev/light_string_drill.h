// coop/dev/light_string_drill.h -- [dev] the drill of the hung strings of lights (coop/world/light_string_sync), the row
// light_string_drill. `on`: the host and client 1, which the rig launches late and rejoins once; the host leads and says
// `rig: VERDICT lightstring PASS|FAIL|INVALID`. `alone`: a host with nobody, its part of step A.
//   A  the host, alone, hangs one and takes it down by the game's verbs: its item is spent and comes back. It hangs one of
//      more points than a guest's bound and one lit; the guest that comes has both, point for point.
//   B  each hangs one with the item in its hand, each takes the other's down, both take one that neither has heard gone:
//      one item in all each time. A granted take said twice gives one item. A string without light crosses dark. Words of
//      one key in one tick: a string the guest is told of and told gone does not hang there; a guest's hanging and take
//      sent together leave the host none and the guest one item.
//   C  asks sent past the guest's own game, each refused by its own reason, and one real hanging refused, whose item
//      comes back with its class.
//   D  the host destroys a string: it goes at the guest. The guest leaves and comes again: what it hung still counts to it.
//   E  the host reads with a bound of 8 points: the guest that came again keeps its save's copy of a longer string.
// Red arms: the row light_string_red, on both peers: silent (B), held, reach, step, share, key, budget (C), pending (B),
// keep (E), drain (B). Each takes one rule of the lane away and the named step fails.

#pragma once

#include <windows.h>

namespace coop::dev::light_string_drill {

// At boot: asks for the presented frames the host counts its short waits in, when the row is set.
void OnBoot();

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::light_string_drill
