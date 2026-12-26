// coop/dev/erie_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the Erie drill's files share.
// erie_drill.cpp holds the arm, the verdict, the words and the tick; erie_drill_world.cpp what the arms read of the world
// and lay into it; erie_drill_host.cpp and erie_drill_client.cpp the two halves of mirror, join, join-drag and saved;
// both roles of the other arms stand in erie_drill_birth.cpp (guest-hold, plush-birth), erie_drill_stay.cpp (leave,
// alone), erie_drill_measure.cpp (measure), erie_drill_walk.cpp (walk) and erie_drill_acts.cpp (a guest's acts: feed to
// collect). Game thread only.

#pragma once

#include "coop/element/element.h"  // ElementType

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::erie_drill::detail {

inline constexpr const char* kTag = "erie";

enum class Arm : uint8_t { Off, Mirror, Join, JoinDrag, Saved, GuestHold, PlushBirth, Leave, Alone, Measure, Walk,
                           Feed, FeedAgain, FeedWrongHash, FeedFull, Hit, Cut, CutBare, Pickup, Collect };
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
uint32_t NamedEid();           // the element id of the host's first name word, 0 before it arrives
void Say(coop::net::Session& s, uint32_t word);   // this peer's word to the other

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
Counted CountDrags();
int CountClass(const wchar_t* cls);

void* MirrorOf(uint32_t eid, coop::element::ElementType type);   // the actor the element id names here, or null
bool HostMayStart(coop::net::Session& s);   // the host's world settled and the client's whole and past its join
bool ClientMayStart();                      // this client's world announced and no join in progress
void* PropClass(const wchar_t* cls);   // a prop class, loaded from its asset when it is not yet
void* LayProp(const wchar_t* cls);     // a prop of it laid ahead of the local player; null when it could not be
void* LayDrag();   // an Erie's drag laid ahead of the local player, its own tick stopped; null when it could not be
// HOST: a cheese into the host's hand and the Erie's own playerUsedOn with the host's player; `eaten` says whether the
// cheese ended inside the call. Null when the call was made, else why the drill could not make it.
const char* HostFeeds(void* erie, bool& eaten);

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

}  // namespace coop::dev::erie_drill::detail
