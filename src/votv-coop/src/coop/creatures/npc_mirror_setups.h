// coop/creatures/npc_mirror_setups.h -- what the rows of npc_mirror_families name for their copies: each row's setUp, the
// steps of the refused BeginPlay (Family::setUp, false when a step did not run), and the pose drive's arms a row names
// as its onMirror. Src-local, for the creature lanes. Coop layer; game thread.

#pragma once

#include "coop/element/element.h"  // ElementId

#include <cstdint>

namespace coop::npc_mirror_brain {

bool SetUpFossilhound(void* actor, bool adopted);
bool SetUpKrampus(void* actor, bool adopted);
bool SetUpFunguy(void* actor, bool adopted);
bool SetUpGoreSlither(void* actor, bool adopted);
bool SetUpAntibreather(void* actor, bool adopted);
bool SetUpErie(void* actor, bool adopted);
bool SetUpMurderfur(void* actor, bool adopted);
bool SetUpWispB(void* actor, bool adopted);
bool SetUpArirFollower(void* actor, bool adopted);
bool SetUpPigBeater(void* actor, bool adopted);
bool SetUpGunStealer(void* actor, bool adopted);
bool SetUpGray(void* actor, bool adopted);
bool SetUpScoutBall(void* actor, bool adopted);

void ArmWispLanding(coop::element::ElementId eid);
void ArmBeams(coop::element::ElementId eid);
void ArmDeerFloor(coop::element::ElementId eid);

// [dev] The count behind npc_mirror_brain::AdoptedKickSkips.
uint32_t KickSkipCount();

}  // namespace coop::npc_mirror_brain
