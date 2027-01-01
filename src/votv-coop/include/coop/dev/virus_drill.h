// coop/dev/virus_drill.h -- [dev] the two-game drill of a virus signal's screens (coop/interactables/virus_screens), the
// row virus_drill on the host and client 1. The host leads and says 'rig: VERDICT virus-screens PASS|FAIL|INVALID'.
// measure: once the guest stands in the world, the host calls the desk's virusEvent, the function its SAVE button calls
// for the signal named "virus". Both peers read every 100 ms how many of the desk widget's 14 death screens are visible,
// by each widget's own Visibility, and the panel's virusAlpha, and say each change of the count with the time since the
// begin. The verdict is the guest's: PASS when its count had reached 14 before the end and is 0 after it; FAIL when the
// end was handled with the highest count under 14; a begin or an end that never came is INVALID, with what the host
// last said.

#pragma once

#include <windows.h>

namespace coop::dev::virus_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::virus_drill
