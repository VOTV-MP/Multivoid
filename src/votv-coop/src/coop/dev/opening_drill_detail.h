// coop/dev/opening_drill_detail.h -- the opening drill's shared parts (private to its units): the words between the two
// peers, what failed or could not be measured, the world's readings and the key taps on one box or burger.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace coop::net { class Session; }
namespace coop::director { class AimFan; }

namespace coop::dev::opening_drill::detail {

// A marker's top byte is its word; the low 24 bits are its argument.
enum class Word : uint32_t {
    // the guest's
    Arrived = 1,  // bit 0 the walk reached the host, bit 1 the achievement watch is live here
    Replied = 2,  // the host's answer to step n's ask is in
    Held = 3,     // step n's checks on the guest are done
    NoAsk = 4,    // step n's tap sent nothing
    Failed = 5,   // a Fail the guest saw
    Missed = 6,   // a Miss the guest could not measure
    // the host's
    IdLow = 16,   // half of an element id: bits 16..23 its index (0 the box or burger), bits 0..15 the half
    IdHigh = 17,
    Press = 18,   // step n: tap the named box or burger
    Born = 19,    // the host's births of the step are named: n of them
};
inline constexpr size_t kWords = 32;

// What could not be measured, each one a clause of the INVALID verdict.
enum class Miss : uint32_t {
    None = 0,
    GuestNeverReady, GuestWalk, GuestBody, AchievementWatch, Spawn, NoEid, NeverRested, NeverCopied, Aim, PressStub,
    NotEntered, SecondNotEntered, AskNotPending, NoAnswer, NotHeld, NeverHeldItems, BornNoEid, AltField, AdvanceRead,
    NotStoryMode, AdvanceFull, AdvanceCall, GuestSilent, AdvanceAbsent, AdvanceDone, HostBody, BoxHeight, NoSpot, LineMissed, Count,
};

// What the drill judged wrong, each one the reason of its FAIL verdict.
enum class Fail : uint32_t {
    None = 0,
    ControlPlainOpened, ControlAltStayed, ControlItems, BornAlone, TwoAsks, PlainAsked, Refused, HostBoxStayed,
    HostItems, HandNotEmpty, CountStill, GuestCountMoved, HostAward, GuestAwardAgain, PlainOpened,
    NoAward, AwardTwice, BurgerGone, BurgerFood, StillPulled, Count,
};

// The steps the guest taps: 2 a loose box at rest, 3 a standing box, 4 a standing box without Alt, 5 and 6 a burger.
inline constexpr bool IsBurgerStep(int step) { return step >= 5; }

inline constexpr uint64_t kBoundMs = 60000;   // a wait past this is not measured
inline constexpr uint64_t kWalkBoundMs = 200000;
inline constexpr float kAheadCm = 100.f;      // the box or burger stands this far ahead of its presser
inline constexpr float kBodyOffDeg = 10.f;    // the body faces the target within this when it is tapped

// ---- words and the verdict (opening_drill.cpp) ----
uint64_t Now();
void Fact(const char* fmt, ...);
void Send(Word word, uint32_t arg = 0);
void SendId(uint32_t index, uint32_t eid);    // the two halves
bool NextWord(Word& word, uint32_t& arg);     // the next unread word of this session
void Invalid(Miss what);                      // the host says the verdict; the guest tells the host
void Failed(Fail what);                       // the same, for a FAIL
void Passed();                                // host: PASS
bool Over();                                  // a verdict was said or sent: no later step runs

// The watches' readings. A box's player_use entries are counted from WatchBox on, a burger's playerGrabbed likewise.
void WatchTarget(void* actor);
uint32_t Entries();
uint32_t AwardCalls();                        // calls for "burgerFinder", each cancelled, since this session started
bool AwardWatchLive();                        // the achievement watch is registered, live and has seen a call

// ---- the world (opening_drill_world.cpp) ----
void* Me();
bool Live(void* actor);
uint32_t EidOf(void* actor);
void* SpawnOrderBox(const ue_wrap::FVector& at, bool standing);   // holds a cup (a prop_C) and a roll of tape
void* SpawnBurger(const ue_wrap::FVector& at);                    // frozen, as the game makes it
void* SpawnTape(const ue_wrap::FVector& at);                      // a loose light thing
int PullsHeavy();                                                 // mainPlayer_C::grabsHeavy: 1 or 0, -1 when it did not read
// The point `ahead` cm from `from` along the flat direction, at its height.
ue_wrap::FVector Beside(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float ahead);
float BoxHeight(void* box);                                       // cm, 0 when it did not read
// Where a box of `height` cm lies on the ground beside a player at `from`, on ground as high as the player's own: `dir`
// first, then the other sides. A box is about a metre tall, so there its top is just above the use key's line.
bool GroundSpot(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float height, ue_wrap::FVector& out);
// Where a burger stands at the height of a player at `from`, with nothing between it and that player's eye: `dir` first, then
// the other sides.
bool SeenSpot(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, ue_wrap::FVector& out);
// What the use key's own line meets now: level from the capsule's centre, 150 cm ahead, as the game traces it.
void* UseLineHit();
void SayLook(void* target);                                       // what the look and a line to the target meet
bool IsBox(void* actor);                                          // an order box, not a burger
ue_wrap::FVector FlatDir(const ue_wrap::FVector& from, const ue_wrap::FVector& to);
void Items(std::vector<void*>& out);                              // every live actor of the items' classes, sorted
// The items born since `before` within reach of `near_` (all of them when `near_` is null).
void BornNear(const std::vector<void*>& before, const ue_wrap::FVector* near_, std::vector<void*>& out);
void Destroy(const std::vector<ue_wrap::CachedObjRef>& refs);
bool SetAlt(bool on);                                             // the local player's input_alt
void Face(void* target);                                          // level look at it
float OffDeg(void* target);                                       // how far the body's forward is from it, on the floor plane
bool Holds(void* actor);                                          // the local player's hand has this actor
bool HandEmpty();
void LetGo();                                                     // whatever the local player holds is let go

// saveSlot's "burger" advancement on this machine; false when the arrays did not read.
struct Advancement {
    bool present = false, completed = false;
    int32_t progress = 0, target = 0;
};
bool ReadAdvancement(Advancement& out);
bool StoryMode();                                                 // progressAdvancement does nothing outside it

// ---- the taps on one target (opening_drill_press.cpp) ----
enum class Tap : uint8_t { Plain, Alt, AltTwice };
struct Tapped {
    uint32_t entries = 0;                       // the target's verb entries made by the tap
    std::vector<void*> born;                    // items born on this machine within the tap
    bool held = false;                          // the target is in the hand right after the tap
    uint32_t asks = 0;                          // asks sent by the tap (guest)
    bool pending = false;                       // the newest ask on the target's element is still on its way (guest)
};
// Looks at the target, then taps 38, 41 and 42 in one tick (38 twice for AltTwice) with Alt held for the Alt taps.
class Presser {
public:
    void Start(void* target, uint32_t eid, Tap tap);
    bool Tick();            // true once the tap is made; false while the look is being found
    const Tapped& Result() const { return result_; }
    void Reset();
private:
    ue_wrap::CachedObjRef target_;
    std::shared_ptr<coop::director::AimFan> aim_;
    uint32_t eid_ = 0;
    Tap tap_ = Tap::Plain;
    bool faced_ = false, said_ = false;
    Tapped result_;
};

// ---- the two peers (opening_drill_host.cpp, opening_drill_guest.cpp) ----
void HostTick(coop::net::Session& session);
void HostReset();
void GuestTick(coop::net::Session& session);
void GuestReset();

}  // namespace coop::dev::opening_drill::detail
