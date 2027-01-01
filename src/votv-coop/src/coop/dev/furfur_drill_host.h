// coop/dev/furfur_drill_host.h -- IMPLEMENTATION-PRIVATE: the host's side of the Furfur drill, what its arms share: the
// orders and answers, the drill's Furfur and the watched showing. Game thread.

#pragma once

#include "furfur_drill_detail.h"

#include "coop/creatures/furfur_haunt.h"
#include "coop/net/protocol.h"

namespace coop::dev::furfur_drill::detail {

struct Host {
    coop::net::Session* s = nullptr;
    int step = 0;
    int ticks = 0;       // ticks in this step
    uint64_t since = 0;  // when it began
    ue_wrap::CachedObjRef f;  // the drill's Furfur
    ue_wrap::FVector radius{};  // its radius while it may move
    int setup = 0, retakes = 0;
    ue_wrap::FVector stand{};  // where a guest was put
    uint32_t appears0 = 0, vanishes0 = 0, answers0 = 0;
    int dreamers0 = 0, bones0 = 0;
    uint32_t count0 = 0, count1 = 0;  // an arm's own baselines
    bool flag = false;
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    ToiletWatch watch;
};

void Next(Host& h, int step);
// True, with the verdict INVALID, once this step has waited `bound` on `waiting`.
bool Late(Host& h, const char* waiting, uint64_t bound = kBoundMs);

void Order(Host& h, Cmd cmd, int slot);
// The answer to the newest order to `slot`, once it is in.
bool Answered(int slot, uint32_t& value);
int Hellos(int slot);
// The guest said that its world is ready, and its body stands here: the host bears the body some seconds after the word.
bool Here(int slot);

void* Furfur(const Host& h);
coop::furfur_haunt::DevView View(const Host& h);
// Every Furfur of the map stops appearing, so that the drill's is the only one.
void Quiet(const Host& h);
// The game's own Furfur, born beside `slot`'s player with the stand's chance, radius and delay.
bool Spawn(Host& h, int slot);
// After a showing: its radius as it was born with, and it put back beside `slot`'s player, from where its `move` may place
// it again. A place it took past the map's box would hold it there for good.
bool LetMove(Host& h, int slot);
bool PlayerAt(int slot, ue_wrap::FVector& out);
// The `sens` answers of its current showing, and whether the last said seen.
uint32_t Answers(const Host& h, bool* last = nullptr);

// A watched showing, haunting `slot` and faced by it, with radius.X raised past its distance so that only its view
// keeps it: true once it stands so. `hostFaces` the host's player looks at it all along, else its back is to it.
bool Setup(Host& h, int slot, bool hostFaces);
// After `kKeeps` answers since the setup: 1. It vanished: -1. Neither yet: 0.
int Keeps(const Host& h);
// A showing ended that should have kept: taken again when its own cover line ended it, else FAIL `what`.
void Retake(Host& h, const char* what, int setupStep);
bool Kick(int slot);

// The arms, each a tick of its steps.
void SeenArm(Host& h);
void OwnArm(Host& h);
void LastArm(Host& h);
void AloneArm(Host& h);
void EveryArm(Host& h);
void SkullArm(Host& h);
void ToiletArm(Host& h);

}  // namespace coop::dev::furfur_drill::detail
