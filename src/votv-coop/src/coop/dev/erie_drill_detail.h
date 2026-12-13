// coop/dev/erie_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the Erie drill's files share.
// erie_drill.cpp holds the arm, the verdict, the words and the tick; erie_drill_host.cpp the host's Erie holds and its
// judgements; erie_drill_client.cpp the client's walk, its acts on its copy and its judgements. Game thread only.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::erie_drill::detail {

inline constexpr const char* kTag = "erie";

enum class Arm : uint8_t { Off, Mirror, Feed, Hit, Cut, PickUp, Forged, Join };
// The words of the DevDrillMarker lane (tag kErie). The host's word to the acting slot names the Erie by its element id
// (kData set), the forged arm's second word the far Erie. Control words are below kData.
inline constexpr uint32_t kEnded = 1;   // either peer: it said its verdict, the other stops
inline constexpr uint32_t kActed = 2;   // client to host: its act ran on its copy and any ask it made is sent ahead of this
inline constexpr uint32_t kData = 0x80000000u;

inline constexpr float kAheadCm = 250.f;      // the host lays its Erie hold this far ahead of its player
inline constexpr float kFarCm = 4000.f;       // and the forged arm's second one this far
inline constexpr float kWalkReachCm = 150.f;  // the client walks to within this of its copy
inline constexpr int kWalkDeadlineS = 120;
inline constexpr float kNearCm = 3000.f;      // an Erie this near the host's is counted by the mirror check
inline constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this
inline constexpr uint32_t kForgedEidOffset = 1000000;   // the forged arm's eid of no Erie: the Erie's own plus this

Arm CurrentArm();
bool On();
// The slot whose player acts: slot 2 (the late joiner) in the join arm, else slot 1.
uint8_t ActingSlot();
void Fact(const char* fmt, ...);
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
void EndedByPeer();
void NewLife();
bool Ended();
uint32_t MarkersSince();
uint32_t MarkerToken(uint32_t k);
bool PeerSaid(uint32_t word);
uint64_t Now();

// The living Eries of this world within `radius` of `at`: how many there are, and how many of them no element names.
struct ErieCount { int all = 0; int unnamed = 0; };
ErieCount CountEries(const float at[3], float radius);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::erie_drill::detail
