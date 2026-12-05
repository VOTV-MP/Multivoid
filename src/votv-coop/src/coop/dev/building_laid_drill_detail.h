// coop/dev/building_laid_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the laid pieces drill's files
// share. building_laid_drill.cpp holds the arm, the verdict, the words and the tick; building_laid_drill_host.cpp the host's
// pieces; building_laid_drill_client.cpp the client's judgements. Game thread only.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::building_laid_drill::detail {

inline constexpr const char* kTag = "building-laid";

enum class Arm : uint8_t { Off, Rug, Sticker, Candle, Faucet, Lights, Gone, Join };

// The words of the DevDrillMarker lane (tag kLaid). Control words are below kControlMax; a data word has the high bit set and
// carries a piece: its host element id (16 bits), its arm (4 bits) and, for a string of lights, its point count (8 bits).
inline constexpr uint32_t kEnded = 1;    // either peer: it said its verdict, the other stops
inline constexpr uint32_t kReady = 2;    // client to host: this client's join is over
inline constexpr uint32_t kSeen = 3;     // client to host: the gone arm's copy is held here
inline constexpr uint32_t kAllSent = 4;  // host to client: every piece of the arm is named
inline constexpr uint32_t kGone = 5;     // host to client: the gone arm's piece is destroyed
inline constexpr uint32_t kData = 0x80000000u;

inline constexpr float kAheadCm = 250.f;
inline constexpr int kLightPoints = 3;
inline constexpr uint64_t kBoundMs = 60000;  // every wait that ends on no event says INVALID after this

const wchar_t* ClassOf(Arm arm);
inline constexpr Arm kJoinPieces[] = {Arm::Rug, Arm::Sticker, Arm::Candle, Arm::Faucet};

Arm CurrentArm();
bool On();
void Fact(const char* fmt, ...);
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
bool PeerSaid(uint32_t word);
uint32_t DataCount();
uint32_t DataWordAt(uint32_t n);
uint64_t Now();

uint32_t PieceWord(uint32_t eid, Arm arm, uint32_t extra);
uint32_t EidOfWord(uint32_t word);
Arm ArmOfWord(uint32_t word);
uint32_t ExtraOfWord(uint32_t word);

// A string of lights' points as its record holds them (vectors, all groups). -1 when the record does not read.
int LightPoints(void* actor);

void HostTick(coop::net::Session& s);
void ClientTick(coop::net::Session& s);

}  // namespace coop::dev::building_laid_drill::detail
