// coop/dev/end_drill_detail.h -- what the end drill's files share: the words on the drill marker, the verdict, the watch
// on an actor's end, the guest's count of the two destroys, the things a leg makes, and the legs. Impl-private: nothing
// outside coop/dev includes it. Game thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::end_drill::detail {

// One marker a step, all under one tag: the word in the low byte, its value above it (24 bits). Both directions ride the
// reliable lane the lanes' own destroys ride, so a word is behind every destroy its sender sent before it.
enum class Word : uint32_t {
    // host to guest
    kNpcMade = 1,   // the creature's element id
    kNpcJudge,      // its id: say what you hold now
    kClumpMade,     // the clump's element id
    kClumpJudge,    // its id
    kPile,          // the element id of one clump that landed
    kPileJudge,     // say how many of those are not live piles here
    kEyerMade,      // the host's eye's number
    kEyerJudge,     // its number
    kEndYourCopy,   // its number: end your own copy of my eye
    kGuestEyer,     // make an eye of your own
    kGuestHook,     // the cup's element id, kControlBit for the control: plant a hook on it
    kGuestEnd,      // my copy of yours stands: end yours
    kCleanup,       // the control is judged: drop your own row
    kPropMade,      // the prop's element id
    kPropJudge,     // its id
    kBurstNew,      // a burst's number: its element ids follow
    kBurstEid,      // one of them
    kBurstJudge,    // say how many stand and how many were not told once
    kDone,          // the verdict is said
    // guest to host
    kReady = 32,    // the guest's world is up
    kStands,        // the copy asked for stands here
    kResult,        // the judgement: the flags below, the destroy count shifted by kCountShift
    kMade,          // the number of the guest's own eye or hook
    kEnded,         // the guest's end has been handed out here: the flags below
    kCleaned,
    kGone,          // the thing died by itself before its end: make a new one
    kUnmeasured,    // the guest could not measure; its own line says why
};

inline constexpr uint32_t kControlBit = 1u << 16;
inline constexpr uint32_t kStandsBit = 1;    // the copy still stands
inline constexpr uint32_t kRowGoneBit = 2;   // the lane's row for it is gone
inline constexpr uint32_t kMarkGoneBit = 4;  // the copy's brain mark is gone
inline constexpr uint32_t kPileAfterBit = 8;  // a to-pile arrived after the id's destroy
inline constexpr int      kCountShift = 8;

inline constexpr int      kMaxRemade = 5;    // things that died by themselves, replaced in one leg
inline constexpr float    kLifeS = 0.03f;    // the lifespan an end is made with
inline constexpr float    kNight = 0.95f;    // the clock the eyes are made at, as a fraction of the day
inline constexpr int      kBurst = 80;       // props ended in one tick, past the scan's purge threshold
inline constexpr int      kCostBurst = 1000;  // and the burst whose drain is only timed

// ---- the session, the words and the verdict (end_drill.cpp) ----

coop::net::Session* Sess();
void Send(Word w, uint32_t value = 0);       // to the host from the guest, to the guest from the host
bool NextWord(Word& w, uint32_t& value);     // false while none waits

// Said once; the guest is told to stop and nothing runs after it.
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Ended();
bool RunArm();                               // the row is run: a host and its guest

// The watched actor's end of play, heard by the drill's own death-seam handlers, which run after the lane's in the same
// drain: so EndSeen says the drain has passed and the lane's handler ran. `atEnd` runs inside that drain.
void Watch(void* actor, void (*atEnd)() = nullptr);
bool EndSeen();
// Hear the ends of this class's actors too: the clumps', which have no element with a host alone. False without it.
bool HearClass(void* cls);

// ---- what arrived off the wire (end_drill_wire.cpp) ----

// The two destroys that arrived off the wire since `mark`, for one element id.
size_t DestroyMark();
uint32_t DestroysSince(size_t mark, uint32_t eid, bool prop);
// The to-piles that arrived for one element id since `mark`; `followed` when one arrived after the id's PropDestroy.
uint32_t PilesSince(size_t mark, uint32_t eid, bool& followed);
void ResetWire();

// ---- the things a leg makes and reads (end_drill_cast.cpp) ----

void* Me();                                  // this peer's player, live and at the controls, or null
ue_wrap::FVector Beside(void* me, float fwd, float right, float up);  // from its location; me is live
void* SpawnCreature(void* me);
void* SpawnEye(void* me);                    // far behind the player
void* SpawnCup(const ue_wrap::FVector& at);
void* SpawnRain();                           // the game's flesh rain, or null
bool  Falling(void* clump);
// A live falling clump, or null. With `carried`, one the host streams: an element, an open carry, no settle.
void* PickClump(bool carried, uint32_t& eid);
// Every live clump of the world, up to `cap`; returns the count written.
size_t Clumps(void** out, size_t cap);

// ---- the legs (end_drill_npc, _trash, _owned, _prop, _burst, _settle .cpp) ----

struct Leg {
    int      step = 0;
    bool     control = false;
    int      remade = 0;
    uint64_t since = 0;              // when the step began, for the bound
    const char* what = "";           // what the step waits for
    ue_wrap::CachedObjRef actor;     // the thing the leg made
    void*    raw = nullptr;          // its address, for a lane's table after its end
    void*    other = nullptr;        // a mirror or a cup the step holds
    uint32_t eid = 0;
    uint16_t seq = 0;
    bool     held = false;           // the lane's table still held it at the judge
};

void Step(Leg& leg, int step, const char* what);
// The thing died by itself: the leg starts over with a new one, INVALID past kMaxRemade.
void Remake(Leg& leg, const char* why);
void Take(Leg& leg, void* actor);        // the thing just made

// ---- the props and the burst of them (end_drill_prop.cpp, end_drill_burst.cpp) ----

// The drill's own retire of a prop element still held, and the destroy the lane would have told.
void TellEnd(uint32_t eid);

bool MakeBurst(void* me, int count);    // `count` props beside the player; false when one did not spawn
bool BurstEnrolled();                   // every one has its element id
bool BurstStands();                     // every one is still live
bool EndBurst();                        // all given their lifespan in this tick; false when one could not be
void BurstHeard(void* actor, ue_wrap::reflection::SlotId index);  // one actor's end of play
bool BurstEnded();                      // every one's end has been heard
int  BurstHeld();                       // how many the element table still holds
double BurstMs();                       // from the first end heard to the last: the drain's time
void DropBurst();                       // destroy what still stands, and forget the burst
void ResetBurst();                      // forget the burst, for a new session

// Each runs one tick of the host's side of its leg and returns true when the run is over and passed.
bool NpcTick(Leg& leg, bool byDestroy);
bool ClumpTick(Leg& leg);
bool RepileTick(Leg& leg);
void ResetRepile();
bool EyerHostTick(Leg& leg);
bool EyerGuestTick(Leg& leg);
bool HookTick(Leg& leg);
bool MirrorTick(Leg& leg);
bool PropTick(Leg& leg);
bool BurstTick(Leg& leg, bool scanOrder);
bool DestroyCallTick(Leg& leg);
bool SettleTick(Leg& leg);
void ResetSettle();

// ---- the guest and the host alone (end_drill_guest.cpp, end_drill_alone.cpp) ----

void GuestTick();
void ResetGuest();
void AloneTick();
void ResetAlone();

}  // namespace coop::dev::end_drill::detail
