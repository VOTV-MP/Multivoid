// coop/dev/light_string_drill.h -- [dev] the two-game drill of the hung strings of lights (coop/world/light_string_sync), the
// row light_string_drill on the host and client 1. The host leads and says 'rig: VERDICT light_string PASS|FAIL|INVALID'.
//   join     two strings hang when the guest's save is cut; after the cut the host takes one down and hangs a third. The
//            guest holds the two that stand, once each.
//   host     the host hangs one with the item in its hand, by the clicks' own bodies: the guest has it, point for point, lit.
//   guest    the guest hangs one: the host has it, the guest still holds one of it, and its item is spent.
//   taken    the guest takes the host's down: it is gone from both worlds and the guest has the item.
//   back     the host takes the guest's down: gone from both.
//   both     guest and host take the same string at once: it is gone and one item was made.
// Red: the row's value `red`.

#pragma once

#include <windows.h>

namespace coop::dev::light_string_drill {

DWORD WINAPI Thread(LPVOID);

// HOST, save_transfer: the world of slot `peerSlot` was just cut.
void NoteCaptured(int peerSlot);

}  // namespace coop::dev::light_string_drill
