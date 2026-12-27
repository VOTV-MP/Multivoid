// coop/dev/sleep_events_drill_detail.h -- what the sleep events drill's files share: the words on the drill marker, the
// verdict, the host's step and its bound, the engine reads, one rest of a player and each arm's tick. Impl-private:
// nothing outside coop/dev includes it. Game thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <memory>

namespace coop::net { class Session; }
namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::sleep_events_drill::detail {

enum class Arm : uint8_t { Off, Wake, Dream, Two, Alone };
Arm CurrentArm();

// One tag, kSleepEvents. Host to guest: the word in the low byte, a value above it (24 bits, signed for a place's
// coordinate). Guest to host: the word, the sender's slot above it, then the value.
enum class Word : uint32_t {
    // host to guest
    kEnded = 1,     // the verdict is said (either direction)
    kAtX,           // the event's place, cm, one coordinate a word
    kAtY,
    kAtZ,
    kReady,         // the fixture stands: judge what the join brought
    kSleep,         // walk to the nearest bed and sleep
    kDreamNow,      // the same, at a certain nightmare
    kRestNoBed,     // sleep with no bed
    kKill,          // die by the game's own kill
    kWake,          // wake by the game's own wakeup
    kCheckOwnBed,   // does the bed slept in stand at the event's place?
    kCheckAnyBed,   // does any bed stand at the event's place?
    kHostDreamt,    // the host dreamed the dreamer: it must be told gone
    kClaimAwake,    // send a claim of the dream while awake
    // guest to host
    kCopyRefused = 32,  // the join's copy was refused; the value is the count
    kSlept,
    kRevived,
    kBedHere,
    kDreamerHeld,       // the join told the waiting dreamer
    kGoneHeld,          // the dreamer's end was told
    kClaimed,
    kDreamt,
};

inline constexpr float    kNeed = 30.f;          // the need a rest starts from: it outlasts the nightmare roll's 25 s
inline constexpr float    kBedWalkCm = 150.f;    // the walk to a bed ends this near it
inline constexpr float    kLandedCm = 300.f;     // a body or a bed within this of a place stands there
inline constexpr int      kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 150000;     // a wait that ends on no event says INVALID after this
inline constexpr uint64_t kJoinBoundMs = 400000; // the guests' boot and join, two of them in turn

// ---- the session, the words and the verdict (sleep_events_drill.cpp) ----

coop::net::Session* Sess();
void Say(Word w, uint32_t value = 0);                // a guest, to the host
void Tell(int slot, Word w, int32_t value = 0);      // the host, to one guest
void TellPlace(int slot, const ue_wrap::FVector& at);
bool Took(Word w, int slot, uint32_t* value = nullptr);  // the host: the next word `w` of `slot`, consumed
bool NextWord(Word& w, int32_t& value);              // a guest: the host's words in order

void Fact(const char* fmt, ...);
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Ended();
void Stop();  // another peer said the verdict: this one ends without saying one

// The host's step, and what it waits for: past its bound the run is INVALID and says it.
int  Step();
void Go(int step, const char* what, uint64_t boundMs = kBoundMs);

// ---- the engine reads (sleep_events_drill.cpp) ----

void* Me();                                          // this peer's player, or null
int   CountOf(const wchar_t* cls);                   // live actors of the class, up to 4
bool  GmCall(const wchar_t* fn);                     // one parameterless gamemode verb
bool  LocationOf(void* actor, ue_wrap::FVector& out);
float DistanceCm(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// Where the lane sends a bed event's waker: 100 cm before the event's place and 80 up.
ue_wrap::FVector SentTo(const ue_wrap::FVector& eventAt);
bool StandsAt(void* actor, const ue_wrap::FVector& at);  // within kLandedCm

// The host's side of a fixture and its guests.
void* Spawn(const wchar_t* cls, const ue_wrap::FVector& at);
bool  StandBedEvent(const ue_wrap::FVector& at);  // a bedEvent_C; false, INVALID said, when none spawns
bool  NoGuestYet();                               // false, INVALID said, when a guest is connected before the fixture
bool  MayStart(int slot);                         // in the world, its join bracket closed, its body standing here
void* PuppetBody(int slot);
bool  Resting(int slot);                          // its report here says it rests

// ---- one rest of this peer's player: the walk to the nearest bed, then gamemode.sleep on it ----

struct Rest {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    ue_wrap::CachedObjRef bed;
    bool Start(void* me);      // false: no bed or no walk (INVALID said)
    // 0 while it walks, 1 once the sleep ran, -1 when it failed (INVALID said). `certain`: the bed's nightmare chance is
    // set to 1 first.
    int  Tick(bool certain);
    void Cancel();
};

// ---- the arms (one file each; the host alone is in the wake file) ----

void GuestTick();
void GuestReset();
void WakeTick();
void AloneTick();
void WakeReset();
void DreamTick();
void TwoTick();

}  // namespace coop::dev::sleep_events_drill::detail
