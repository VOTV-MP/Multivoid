// harness/autotest/hacksaw_drill.h -- TEST-ONLY: what the hacksaw drill's arms share: the saw in the local player's hand,
// its cut started by its own use verb, its end, the count of what stands near the prop, and the desk it saws. The arm that
// needs three games is autotest_hacksaw_two.cpp; the others are autotest_hacksaw.cpp.

#pragma once

#include "fixture_stage.h"

#include <cstdint>
#include <string>

namespace harness::autotest::hacksaw_drill {

namespace fs = harness::autotest::fixture_stage;

inline constexpr const char* kTag = "hacksaw";

// The saw in the local hand, by the game's own hold; a client then waits for its hand lane to announce it, so the host
// judges its cut against that hand. False after a verdict.
bool TakeSaw(bool client);

// The saw's own use verb on what the player is aimed at: the saw runs its gates and takes its target, and the cut's
// duration is shortened. False after a verdict, an INVALID when the saw took no target.
bool FireCut(const fs::Target& t);
bool StartCut(const fs::Target& t);   // the aim, then FireCut

float SawFloatNow(const wchar_t* name);   // -1 when it does not read
bool SawEnded();   // its completeSaw clears `sawingProp`
int TickEnabled();   // 1, 0, -1 when it did not run

// HOST: a desk in front of the player in `slot`, filled with two discs so a cut has a spill to compare. False after a
// verdict.
bool SpawnDesk(fs::Target& t, int slot);

struct Reading {
    int scrap = 0, others = 0;
};
std::string Show(const Reading& r);
bool Parse(const std::string& s, Reading& r);

int ScrapNear(const ue_wrap::FVector& at);
int OthersNear(const fs::Target& t);   // every prop near but the target and the scrap: what a spill adds
// HOST: the scraps near that a client's process gave their element id, a birth this peer did not make.
int GuestBornScrapNear(const ue_wrap::FVector& at);

// The prop is gone on this peer, then what stands near it. A client passes the copy it held, which must have gone by the
// host's destroy, and `want`, the host's reading; the host passes neither and waits for the scrap and the two discs.
bool Watch(const char* me, const fs::Target& t, const Reading& before, void* copy, const Reading* want, Reading& out);

void RunTwoHost();     // the arm `two`, both peers' halves
void RunTwoClient();

}  // namespace harness::autotest::hacksaw_drill
