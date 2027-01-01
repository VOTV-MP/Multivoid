// coop/dev/madness_drill.h -- [dev] the two-game drill of the madness combat event (coop/world/madness_sync), the row
// madness_drill on the host and client 1. The host leads and says 'rig: VERDICT madness PASS|FAIL|INVALID'. The event is
// begun by its master's birth, a grunt rolled by the master's own spawnGrunt, a kill made by a grunt's end on the host.
// What the host has said is judged on the guest behind a drill marker sent after it; what no word of the host's tells (the
// track, a grunt's walk, the grunts' breaking) is waited for, and past its bound the run is INVALID.
//   play  the guest stands 300 m from the host. The event begins on both games; five guns lie by the guest on both, neither
//         game holds more, and the guest's copy of the event made none; one roll makes a grunt about each, and the guest's
//         comes at the guest; a kill counts on both; the track's end ends the event and its grunts on both.
//   join  the event begins before the guest's save is taken, with a kill: the guest comes into the event with its track, its
//         kills, the host's five guns and five of its own.
//   return  the guest takes the event's pistol into its hand, leaves and comes back during the event: it is given no second
//         set, and the log says what became of the gun. The rig relaunches it at 'madness: guest ready to rejoin'.
//   shots the guest shoots a grunt the host stands, by the fire key, with the pistol, the fun gun and the automatic one,
//         until its copy ends: each gun passes when the host's count rose by one. A measure: nothing is changed by it.
// Reds (madness_red): start, guns, served, score, end, join, again, count (the host: the stood grunt is not counted), copy
// (the guest).

#pragma once

#include <windows.h>

namespace coop::dev::madness_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::madness_drill
