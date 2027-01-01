// coop/dev/virus_drill.h -- [dev] the two-game drill of a virus signal's screens (coop/interactables/virus_screens), the
// row virus_drill on the host and client 1. The host leads and says 'rig: VERDICT virus-screens PASS|FAIL|INVALID'.
// Each peer reads how many of the desk's 14 death screens are visible, and says each change with the time since the begin.
// measure: one event by the desk's own virusEvent; the guest's count must reach 14 before the end and be 0 after it.
// run, with a rejoin of the guest, five steps. show: the guest's screens come up. gone: they go at the end, with the
// powerDown sound. late: a begin sent 10 s late; the end waits for the chain, and no screen is left. alone: the guest
// leaves during an event, and the host's screens come and go. join: the guest comes back during one and gets its begin.
// Each event waits for the blackout of the one before to be over. Reds: virus_red.

#pragma once

#include <windows.h>

namespace coop::dev::virus_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::virus_drill
