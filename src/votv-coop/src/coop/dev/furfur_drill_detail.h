// coop/dev/furfur_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the Furfur drill's files
// share. furfur_drill.cpp holds the arms' names, the verdicts and the words; furfur_drill_eyes.cpp what any peer does
// with its own player and reads of its own world; furfur_drill_client.cpp the guests' side of the host's orders;
// furfur_drill_host.cpp the host's fixtures; furfur_drill_arms.cpp the two-player and one-player arms;
// furfur_drill_every.cpp the arm with a second guest; furfur_drill_births.cpp the skull's and the toilet's. Game
// thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <memory>

namespace coop::net { class Session; }
namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::furfur_drill::detail {

enum class Arm : uint8_t { Off, Seen, Own, Last, Alone, Skull, Every, Toilet };

// The host's orders to one guest; a guest answers each once, Hello being what it says unasked when its world is ready.
enum class Cmd : uint8_t {
    Hello,
    Base,      // note its counts of dreamers, bones and vanishings
    Face,      // turn to the shown Furfur and keep facing it; answers once its own copy reads rendered
    NearLook,  // walk near, face, then: 1 its copy's eyes are on guest 1, 0 on its own, 2 told none, 3 cannot judge
    Away,      // turn its back; answers once its copy no longer reads rendered
    Dream,     // 1 when its next nightmare is the Furfur's
    Copy,      // 1 once a copy shows, 2 told none, 3 told and not drawn
    Kill,      // die by the game's own kill; answers once it lives again
    Skull,     // take a wend skull into its hand and let it go
    Watch,     // count the Furfurs that show at the toilet
    Count,     // that count
    Use,       // use the toilet; answers once a Furfur stands at it
    Report,    // once the vanishing and bones are here: dreamers, bones, shown at the toilet and haunted slot, packed
    Ask,       // send the toilet's ask itself
    End,
};

inline constexpr uint64_t kBoundMs = 90000;  // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kBootMs = 300000;  // and a wait on a peer's boot, after this
inline constexpr int kKeeps = 30;            // `sens` answers in one showing for "it keeps"
inline constexpr int kRetakes = 3;           // a showing its own cover line ended is taken again
inline constexpr float kRadiusNear = 1500.f, kRadiusFar = 2300.f;  // its `radius`, X and Y, for the stand
inline constexpr float kMapHalfCm = 70000.f;  // the half side of the box its `move` starts from

Arm TheArm();
const char* ArmName(Arm arm);
uint64_t Now();
void Fact(const char* fmt, ...);
// The arm's one verdict, under its own tag (furfur-<arm>); nothing of the drill runs after it.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* fmt, ...);
bool Ended();

// The words (tag kFurfur): an order names its command, its slot and its number; an answer names the same and a value.
uint32_t OrderWord(Cmd cmd, int slot, uint32_t seq);
uint32_t AnswerWord(Cmd cmd, int slot, uint32_t seq, uint32_t value);
struct Word {
    Cmd cmd = Cmd::Hello;
    int slot = 0;
    uint32_t seq = 0;
    uint32_t value = 0;
    bool answer = false;
};
Word ReadWord(uint32_t token);

// ---- any peer's own player and world (furfur_drill_eyes.cpp) ----------------------------------

// A Furfur that shows in this world, or null. Walks the object array: at a step, never each tick.
void* FindShown();
// Its radius.X and radius.Y set, Z kept.
bool Reach(void* furfur, float nearCm, float farCm);
// This player's camera turned to it, or its back to it.
void Face(void* furfur);
void TurnAway(void* furfur);
// WasRecentlyRendered(0.1), this machine's own answer.
bool Rendered(void* furfur);
int CountDreamers();
int CountBones();
void* FirstToilet();
// The shown Furfurs within 3 m of `at`, each counted once for as long as the tally lives.
struct ToiletWatch {
    ue_wrap::FVector at{};
    ue_wrap::CachedObjRef seen[4];
    int count = 0;
    bool on = false;
    void Look();
};
// A walk to within 5 m of it, on the director.
std::shared_ptr<coop::director::BackgroundWalk> WalkNear(void* furfur);

// ---- the two halves ---------------------------------------------------------------------------

void HostTick(coop::net::Session& s);
void ClientTick(coop::net::Session& s);

}  // namespace coop::dev::furfur_drill::detail
