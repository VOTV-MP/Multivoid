// coop/dev/furfur_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the Furfur drill's files share.
// furfur_drill.cpp holds the arms, the verdicts and the words; furfur_drill_host.cpp the host's fixtures and judgements;
// furfur_drill_client.cpp the clients' steps and words. Game thread only.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::furfur_drill::detail {

enum class Arm : uint8_t { Off, Seen, Haunt, Forged, Skull, Join };
inline constexpr int kMaxArms = 5;

// The words of the DevDrillMarker lane (tag kFurfur). A client's word carries the arm it answers in its bits 8..11; the
// host's arm start carries kArmBit and the arm, and its naming of a Furfur kEidBit and the element id.
inline constexpr uint32_t kShown = 1;        // slot 1: its copy showed at the host's word
inline constexpr uint32_t kNotAsked = 2;     // slot 1: its copy met its `disappear` and asked the host nothing
inline constexpr uint32_t kForged = 3;       // slot 1: its forged FurfurSeen is sent
inline constexpr uint32_t kJoinRefused = 4;  // slot 2: a copy's own `move` or `appear` was refused
inline constexpr uint32_t kJoinRan = 5;      // slot 2: a copy's own `move` or `appear` ran
inline constexpr uint32_t kDropped = 6;      // slot 1: its drop of the skull ran
inline constexpr uint32_t kEnded = 7;        // host: every arm's verdict is said
inline constexpr uint32_t kArmBit = 0x40000000u;
inline constexpr uint32_t kEidBit = 0x80000000u;
inline uint32_t ArmWord(uint32_t word, Arm arm) { return word | (static_cast<uint32_t>(arm) << 8); }

inline constexpr float kFixtureCm = 600.f;   // the Furfur stands this far from slot 1
inline constexpr int kSkullTen = 10;         // a burning wend skull's Furfurs
inline constexpr uint64_t kBoundMs = 90000;  // every wait that ends on no event says INVALID after this

// The arms this run names, in order, and their count.
const Arm* Arms(int& count);
const char* ArmName(Arm arm);
bool On();
uint64_t Now();
void Fact(const char* fmt, ...);
// One arm's verdict, under its own tag (furfur-<arm>).
void Invalid(Arm arm, const char* fmt, ...);
void Fail(Arm arm, const char* fmt, ...);
void Pass(Arm arm, const char* fmt, ...);
// HOST: every arm is judged: the clients are told and the run's end is said.
void EndAll();
bool Ended();
// True once a peer has sent `word` under the tag in this session.
bool PeerSaid(uint32_t word);
// The last word received with `bit` set (the bit cleared), or 0.
uint32_t PeerLast(uint32_t bit);

void HostTick(coop::net::Session& s);
void ClientTick(coop::net::Session& s);

}  // namespace coop::dev::furfur_drill::detail
