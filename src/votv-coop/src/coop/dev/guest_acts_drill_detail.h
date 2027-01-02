// coop/dev/guest_acts_drill_detail.h -- what the guest's acts drill's files share: the words the two peers say, the host's step,
// the helpers and each part's two halves. Impl-private: nothing outside coop/dev includes it. Game thread.

#pragma once

#include "coop/dev/director/director.h"

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <memory>

namespace coop::net { class Session; }

namespace coop::dev::guest_acts_drill::detail {

// The marker's token: a word in the top byte, its value (an element id, a count, a reason) below it.
enum class Word : uint32_t {
    // the host to the guest
    Unhook = 1, ReadSack, Hang, ReadHung, Grab, Hit, ReadShards, Whole, Plant, Use, ReadPlant, BoxId, ThrowDrive, ReadBox,
    CarryBox, SetDown, OwnDrive, Over,
    // the guest to the host
    Failed, Missed, Pressed, SackRead, Hung, HungRead, ShardsRead, WholeKept, Stood, Used, PlantRead, Threw, BoxRead, Carried,
    Down,
};

// Why the guest failed or could not measure; the host says the text.
enum class Why : uint32_t {
    PressSentNothing, Refused, TwoSacks, GhostSack, ShardsMore, Asked, HandFull, TwoPlants, BoxMore, HeldRefused,   // a FAIL
    NoDrone, NoAim, NoWalk, NoCopy, NoGrab, NoHit, NotJudged, NoSeed, NoMound, NoHole, NoUse, NeverRead, NeverMet, NoThrow,
};
const char* WhyText(uint32_t why);

inline constexpr const char* kTag = "[GUEST-ACTS]";
inline constexpr uint64_t kRestMs = 3000;        // after an act: its effects have crossed and settled
inline constexpr uint64_t kGuestBoundMs = 30000;   // the guest's read of the host's result; past it, INVALID

struct Heard {
    Word     word;
    uint32_t value;
};

uint64_t Now();
void* Me();
void Send(coop::net::Session& s, Word w, uint32_t value = 0);
void GuestFail(coop::net::Session& s, Why why);
void GuestMiss(coop::net::Session& s, Why why);

// HOST: the step of the part under way, set and timed; Next resets the bound.
int Step();
uint64_t In();
void Next(int step);
// HOST: the part's step of the sheet, said in the log and in its verdict.
void Phase(const char* name);
void Fail(coop::net::Session& s, const char* why);
void Miss(coop::net::Session& s, const char* why);

// The live prop of element id `eid` once it is here with its key, else null.
void* Copy(uint32_t eid);
// HOST: the guest's puppet actor, or null.
void* GuestBody();
// The live instances of the class named `cls`.
uint32_t CountOf(const wchar_t* cls);
int Instances(const wchar_t* cls, void** out, int cap);
float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// `actor`'s element id, or 0.
uint32_t EidOf(void* actor);
// HOST: a prop of the asset `path` on the floor `aheadCm` ahead of the guest and `sideCm` to its right; null when it could not.
void* LayByGuest(const wchar_t* path, float aheadCm, float sideCm);
// Turns the local view to `at`.
void Look(const ue_wrap::FVector& at);

// One director walk, polled: 0 walking, 1 there, 2 it failed.
class Walk {
public:
    void Start(const ue_wrap::FVector& to, float reachCm, bool carry = false, void* through = nullptr);
    int State() const;
    void Stop();

private:
    std::shared_ptr<coop::director::BackgroundWalk> walk_;
};

// The parts. Host: one tick, true once the part passed. Guest: a word from the host, and a tick for what it has under way.
namespace sack {
bool Host(coop::net::Session& s, const Heard* heard);
void GuestWord(coop::net::Session& s, Word w, uint32_t value);
void GuestTick(coop::net::Session& s);
void Reset();
}  // namespace sack
namespace breaks {
bool Host(coop::net::Session& s, const Heard* heard);
void GuestWord(coop::net::Session& s, Word w, uint32_t value);
void GuestTick(coop::net::Session& s);
void Reset();
}  // namespace breaks
namespace hole {
bool Host(coop::net::Session& s, const Heard* heard);
void GuestWord(coop::net::Session& s, Word w, uint32_t value);
void GuestTick(coop::net::Session& s);
void Reset();
}  // namespace hole
namespace drive {
bool Host(coop::net::Session& s, const Heard* heard);
void GuestWord(coop::net::Session& s, Word w, uint32_t value);
void GuestTick(coop::net::Session& s);
void Reset();
}  // namespace drive

}  // namespace coop::dev::guest_acts_drill::detail
