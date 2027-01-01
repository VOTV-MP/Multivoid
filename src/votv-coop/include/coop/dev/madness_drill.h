// coop/dev/madness_drill.h -- [dev] the two-game drill of the madness combat event (coop/world/madness_sync), the row
// madness_drill on the host and client 1. The host leads and says 'rig: VERDICT madness PASS|FAIL|INVALID'. The event is
// begun by its master's birth, a grunt rolled by the master's own spawnGrunt, a kill made by a grunt's end on the host.
// The host's word is judged on the guest behind a drill marker; what no word tells is waited for, INVALID past its bound.
//   play  the guest stands 300 m from the host. The event begins on both games; five guns lie by the guest on both, neither
//         game holds more, and the guest's copy of the event made none; one roll makes a grunt about each, and the guest's
//         comes at the guest; a kill counts on both; the track's end ends the event and its grunts on both.
//   join  the event begins before the guest's save is taken, with a kill: the guest comes into the event with its track, its
//         kills, the host's five guns and five of its own.
//   return  the guest takes the event's pistol into its hand, leaves and comes back during the event: it is given no second
//         set, and the log says what became of the gun. The rig relaunches it at 'madness: guest ready to rejoin'.
//   shots the guest shoots a grunt the host stands on ground found round it, by the fire key: pistol, fun gun,
//         automatic. A gun passes on a hit seen on the copy, a shot report of it the host accepted and none refused, the
//         host's grunt ended and its count up one; the first to fail ends the run. The master's tick and points, changed
//         so that it rolls no grunt, are put back at the leg's end.
// Reds (madness_red): start, guns, served, score, end, join, again, count, rule (the host); copy (the guest).

#pragma once

#include <windows.h>

namespace coop::dev::madness_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::madness_drill
