// coop/dev/erie_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the Erie drill's files share.
// erie_drill.cpp holds the arm, the verdict, the words and the tick; erie_drill_world.cpp what the arms read of the world
// and lay into it; erie_drill_host.cpp and erie_drill_client.cpp the two halves of mirror, join, join-drag and saved;
// both roles of the other arms stand in erie_drill_birth.cpp (guest-hold, plush-birth), erie_drill_stay.cpp (leave,
// alone), erie_drill_measure.cpp (measure), erie_drill_walk.cpp (walk), erie_drill_acts.cpp (a guest's acts: feed to
// collect, feed-kept), erie_drill_lift.cpp (pickup, pickup-throw, pickup-fall, pickup-leave), erie_drill_born.cpp
// (born-parked), erie_drill_meal.cpp (eat-seen, join-eating), erie_drill_turn.cpp (feed-turn), erie_drill_carry.cpp (carry),
// erie_drill_evil.cpp (evil), erie_drill_save.cpp (join-own-save) and erie_drill_many.cpp (many). Game thread only.

#pragma once

#include "coop/element/element.h"  // ElementType

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::erie_drill::detail {

inline constexpr const char* kTag = "erie";

enum class Arm : uint8_t { Off, Mirror, Join, JoinDrag, Saved, GuestHold, PlushBirth, Leave, Alone, Measure, Walk,
                           Feed, FeedAgain, FeedWrongHash, FeedFull, Hit, Cut, CutBare, Pickup, Collect, BornParked, EatSeen,
                           FeedTurn, Carry, Evil, JoinEating, JoinOwnSave, Many, FeedKept, FeedKeptFull, PickupThrow,
                           PickupFall, PickupLeave };
// The words of the DevDrillMarker lane (tag kErie). The host's word to the client names an Erie by its element id
// (kData set). Control words are below kData.
inline constexpr uint32_t kEnded = 1;   // either peer: it said its verdict, the other stops
inline constexpr uint32_t kGo = 2;      // host to client: act now
inline constexpr uint32_t kActed = 3;   // client to host: the client's act is made
inline constexpr uint32_t kReady = 4;   // client to host: it stands by the Erie with its item
inline constexpr uint32_t kAgain = 5;   // host to client: act a second time
inline constexpr uint32_t kActedAgain = 6;   // client to host: the second act is made
inline constexpr uint32_t kData = 0x80000000u;

inline constexpr int kSlot = 1;               // the client the drill judges
inline constexpr float kAheadCm = 250.f;      // the host lays ahead of its player, a guest ahead of its own
inline constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this

inline constexpr const wchar_t* kLiving[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C"};
inline constexpr const wchar_t* kDrags[] = {L"erieDrag_C", L"erieDrag_evil_C", L"erieDrag_good_C"};

// The element a living Erie stands under, and an Erie's drag.
inline constexpr coop::element::ElementType kErieType = coop::element::ElementType::Npc;
inline constexpr coop::element::ElementType kDragType = coop::element::ElementType::WorldActor;

Arm CurrentArm();
bool On();
void Fact(const char* fmt, ...);
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
bool Heard(uint32_t word);     // the other peer's word arrived
bool DataWord(uint32_t n, uint32_t& out);   // the value of the other peer's n-th data word (kData set), once it arrived
uint32_t NamedEid();           // the element id of the host's first name word, 0 before it arrives
void Say(coop::net::Session& s, uint32_t word);   // this peer's word to the other
bool Captured();               // the host: the save the joiner is sent has been cut
void NoteCaptured(int slot);
// How far apart two yaws stand, degrees.
inline float YawOff(float a, float b) { return std::fabs(std::remainder(a - b, 360.f)); }
// A signed number as a data word's value, and back.
inline uint32_t Signed(int v) { return (static_cast<uint32_t>(v) + 0x40000000u) & ~kData; }
inline int Unsigned(uint32_t v) { return static_cast<int>(v) - 0x40000000; }

// The step's clock: a wait that ends on no event says INVALID once its bound passes.
struct Wait {
    uint64_t at = 0;
    void Start();
    bool Late(const char* why, uint64_t boundMs = kBoundMs) const;
};

// The instances of the given classes in this world: how many, how many of them no element names, and one that is named.
struct Counted { int all = 0; int unnamed = 0; uint32_t eid = 0; };
Counted CountOf(const wchar_t* const* classes, size_t n);
Counted CountLiving();
void* TheLiving();   // a living Erie that stands here, null when none does
Counted CountDrags();
int CountClass(const wchar_t* cls);

void* MirrorOf(uint32_t eid, coop::element::ElementType type);   // the actor the element id names here, or null
bool HostMayStart(coop::net::Session& s);   // the host's world settled and the client's whole and past its join
bool ClientMayStart();                      // this client's world announced and no join in progress
void* PropClass(const wchar_t* cls);   // a prop class, loaded from its asset when it is not yet
void* LayProp(const wchar_t* cls);     // a prop of it laid ahead of the local player; null when it could not be
void* LayPropAt(const wchar_t* cls, float ahead, float aside);   // the same at that place from the player, cm
// The same on the nearest ground a walk from the player reaches with no static thing within 6 m to any side: room for a
// carried drag to be turned and thrown. Null when none is found within 40 m.
void* LayPropInTheOpen(const wchar_t* cls);
void* ObjectOf(void* obj, const wchar_t* property);   // an object property's value, null when the class has none
float FloatOf(void* obj, const wchar_t* property);    // a float property's value, -1 when the class has none
bool BoolOf(void* obj, const wchar_t* property);      // a bool property's value, false when the class has none
bool Eating(void* erie);                              // the living Erie's `state` says it eats
void* LayDrag();   // an Erie's drag laid ahead of the local player, its own tick stopped; null when it could not be
// HOST: a cheese into the host's hand and the Erie's own playerUsedOn with the host's player; `eaten` says whether the
// cheese ended inside the call. Null when the call was made, else why the drill could not make it.
const char* HostFeeds(void* erie, bool& eaten);

// What a living Erie shows of a meal, sampled each tick (erie_drill_meal.cpp).
struct Meal {
    bool played = false;    // its montage has played the eat section
    bool playing = false;   // a montage plays on it now
    bool food = false;      // food stood in its hand while the meal played
    bool effect = false;    // the happy effect stood on its spawnEmote
    float at = 0.f;         // where the playing montage stands, its own seconds
    void Sample(void* erie);
};

void LookHostTick(coop::net::Session& s);
void LookClientTick(coop::net::Session& s);
void BirthHostTick(coop::net::Session& s);
void BirthClientTick(coop::net::Session& s);
void StayHostTick(coop::net::Session& s);
void StayClientTick(coop::net::Session& s);
void MeasureHostTick(coop::net::Session& s);
void MeasureClientTick(coop::net::Session& s);
void MeasureOnDisconnect();
void WalkHostTick(coop::net::Session& s);
void WalkClientTick(coop::net::Session& s);
void ActsHostTick(coop::net::Session& s);
void ActsClientTick(coop::net::Session& s);
void ActsOnDisconnect();
void LiftHostTick(coop::net::Session& s);
void LiftClientTick(coop::net::Session& s);
void LiftOnDisconnect();
void BornHostTick(coop::net::Session& s);
void BornClientTick(coop::net::Session& s);
void MealHostTick(coop::net::Session& s);
void MealClientTick(coop::net::Session& s);
void TurnHostTick(coop::net::Session& s);
void TurnClientTick(coop::net::Session& s);
void TurnOnDisconnect();
void CarryHostTick(coop::net::Session& s);
void CarryClientTick(coop::net::Session& s);
void EvilHostTick(coop::net::Session& s);
void EvilClientTick(coop::net::Session& s);
void SaveHostTick(coop::net::Session& s);
void SaveClientTick(coop::net::Session& s);
void ManyHostTick(coop::net::Session& s);
void ManyClientTick(coop::net::Session& s);

}  // namespace coop::dev::erie_drill::detail
