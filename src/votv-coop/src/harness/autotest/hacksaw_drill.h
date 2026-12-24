// harness/autotest/hacksaw_drill.h -- TEST-ONLY: what the hacksaw drill's arms share: the saw in the local player's hand,
// its cut started by its own use verb, its end, the count of what stands near the prop, and the desk it saws. The arms that
// need three games are autotest_hacksaw_two.cpp; the others are autotest_hacksaw.cpp.

#pragma once

#include "fixture_stage.h"

#include <cstdint>
#include <string>

namespace harness::autotest::hacksaw_drill {

namespace fs = harness::autotest::fixture_stage;

inline constexpr const char* kTag = "hacksaw";
inline constexpr float kCutSec = 0.5f;   // the saw's cut lasts this long once started (its own is the prop's volume times its density)

// The saw in the local hand, by the game's own hold; a client then waits for its hand lane to announce it, so the host
// judges its cut against that hand. False after a verdict.
bool TakeSaw(bool client);

// CLIENT, the arm `moving`: the host's stream positions this peer's copy of the desk now. False after a verdict.
bool WaitMoving(const fs::Target& t);
// HOST, the arm `moving`: small hops that keep the desk from coming to rest, until the client's cut has ended it. False
// after a verdict.
bool KeepMoving(const fs::Target& t);

// The saw's own use verb on what the player is aimed at: the saw runs its gates and takes its target, and the cut's
// duration set to `seconds`. False after a verdict: a FAIL when its gates refused a desk the host's stream moves, else an
// INVALID when the saw took no target, its gates refused it, or `moving` was asked of a desk that came to rest.
bool FireCut(const fs::Target& t, float seconds = kCutSec, bool moving = false);
bool StartCut(const fs::Target& t, bool moving = false);   // the aim, then FireCut

float SawFloatNow(const wchar_t* name);   // -1 when it does not read
bool SawEnded();   // its completeSaw clears `sawingProp`
bool SawEndedHere();   // the same, asked on the game thread
// Game thread: the running cut's duration cut short, so the saw's next tick completes it. Nothing when it has no target.
void CompleteOnNextTick();
// Game thread: the scraps of this world that are no mirror of another peer's, so what this machine made.
int ScrapsNotMirroredHere();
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
// Every prop near but the target, the scrap and what a player's hand shows: what a spill adds.
int OthersNear(const fs::Target& t);
// HOST: the scraps near that a client's process gave their element id, a birth this peer did not make.
int GuestBornScrapNear(const ue_wrap::FVector& at);

// The prop is gone on this peer, then what stands near it. A client passes the copy it held, which must have gone by the
// host's destroy, and `want`, the host's reading; the host passes neither and waits for the scrap and the two discs.
bool Watch(const char* me, const fs::Target& t, const Reading& before, void* copy, const Reading* want, Reading& out);

void RunTwoHost();     // the arm `two`, both peers' halves
void RunTwoClient();
void RunLateHost();    // the arm `late`, both peers' halves
void RunLateClient();

}  // namespace harness::autotest::hacksaw_drill
