// harness/autotest/orb_drill.h -- the steps the two arms of the orb drill (the row orb_drill) share. Private to
// autotest_orb.cpp (the value 1, the encounter) and autotest_orb_leave.cpp (leave, the last guest goes mid-encounter).

#pragma once

#include "coop/creatures/orb_authority.h"
#include "ue_wrap/core/types.h"

namespace harness::autotest::orb_drill {

inline constexpr int kStepSec = 120;      // INVALID bound of one step another peer takes
inline constexpr int kEncounterSec = 60;  // INVALID bound: the encounter's ~5 s and its verdict reach the peers

// The live orb copy this machine holds, a host-minted one with an element id. Game thread.
void* FindOrb();

// Turn the local player's view to `at`, or its back on it, through the control rotation. Game thread.
void AimLocalAt(const ue_wrap::FVector& at, bool toward);

// HOST: an orb on the client's puppet. False when the puppet or the mint is not there.
bool MintOnClient();

// The orb lane's counts, read on the game thread.
coop::orb_authority::Counters Counts();

// HOST: the world up, the client's slot ready and its puppet standing, then the host's place is told and the client
// says it has walked away.
bool HostSendsClientAway();

// CLIENT: join over, then the director's walk to a navmesh point `awayCm` from the host; says it is away. `tag` is the
// arm's verdict tag.
bool ClientWalksAway(const char* tag, float awayCm);

// The leave arm, one half per peer (autotest_orb_leave.cpp).
inline constexpr const char* kLeaveTag = "orb-leave";
void RunHostLeave();
void RunClientLeave();

}  // namespace harness::autotest::orb_drill
