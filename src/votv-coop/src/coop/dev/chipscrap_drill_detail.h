// coop/dev/chipscrap_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the chip pile scoop drill's
// files share. chipscrap_drill.cpp holds the arm, the counts and the peer words; chipscrap_drill_host.cpp the host's judge;
// chipscrap_drill_client.cpp the client's scoop and the joiner's count. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::chipscrap_drill::detail {

enum class Arm { Off, Scoop, Joiner, ForgeTool, ForgeGone, ForgeFar };
Arm ArmOf();

inline constexpr const char* kTag = "chipscrap";
inline constexpr const char* kJoinTag = "chipscrap-joiner";
// The verdict tag of the arm: the scoop's is kTag; each forged ask has its own, since a run is one arm.
const char* TagOf(Arm a);
inline const char* Tag() { return TagOf(ArmOf()); }
// An arm in which the client forges its ChipScrapAsk itself (no gate, no swing).
inline bool Forges(Arm a) { return a == Arm::ForgeTool || a == Arm::ForgeGone || a == Arm::ForgeFar; }

// The peer words (harness/autotest/peer_signal), each one line:
inline constexpr const char* kSigSwing = "chipscrap-swing";      // client to host, before the swing: "<eid>"
inline constexpr const char* kSigClient = "chipscrap-client";    // client to host, the swing's end: "<asked> <gone> <hood>"
inline constexpr const char* kSigHost = "chipscrap-host";        // host to client, its effects settled: "<hood>"
inline constexpr const char* kSigSettled = "chipscrap-settled";  // client to host, equal to the host: "<hood> <sounds>"
inline constexpr const char* kSigEnd = "chipscrap-end";          // either peer, the run decided: "<P|F|I> <text>"
inline constexpr const char* kSigWord = "chipscrap-word";        // host to joiner: "<x> <y> <z> <hood>"
inline constexpr const char* kSigJoined = "chipscrap-joined";    // joiner to host: "<hood>"
inline constexpr const char* kSigGone = "chipscrap-gone";        // host to client (forge_gone): the eid of a pile the host destroyed
inline constexpr const char* kSigArmed = "chipscrap-armed";      // host to client (forge_tool, forge_far): its counts are taken, the forged ask may be sent

inline constexpr float kHoodCm = 200.f;       // the chip piles and props counted within this of the pile's place
inline constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this
inline constexpr int kWalkDeadlineS = 120;
// The host's bound on its first wait is the sum of the client's phases before its swing: the walk (kWalkDeadlineS, 120 s),
// the hand and the aim (one kBoundMs of slack) and the wait for the shovel's announce (one kBoundMs), so it is never shorter.
inline constexpr uint64_t kFirstWaitMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 2 * kBoundMs;
inline constexpr float kWalkReachCm = 80.f;   // the camera stands 160 cm up and the shovel's trace is 200 cm
// The pick is by NavMesh route, at any distance: a fresh game's client stands about 500 m (a 535 m route) from the nearest pile, and
// the walk through the director stages itself (director/stage) when its route is long.
inline constexpr float kPickMinCm = 250.f, kPickMaxCm = 1.0e7f;
// forge_far: the pile the forged ask names stands at least this far from the client, and the client does not walk to it.
inline constexpr float kFarPickMinCm = 3000.f;
inline constexpr uint8_t kChipTypeNone = 0xA;  // actorChipPile_C's chipType whose turnIntoScrap mints nothing

// What one peer holds round the pile's place: the distinct chip piles (registered or native), the registered props that
// are not piles, and the sum of those props' element ids, which tells two sets of the same size apart.
struct Hood {
    uint32_t piles = 0;
    uint32_t props = 0;
    uint64_t sum = 0;
    bool operator==(const Hood& o) const { return piles == o.piles && props == o.props && sum == o.sum; }
    bool operator!=(const Hood& o) const { return !(*this == o); }
};
Hood TakeHood(const ue_wrap::FVector& spot);
std::string HoodText(const Hood& h);              // "<piles> <props> <sum>"
std::string HoodWords(const Hood& h);             // "piles=<n> props=<n>", for a verdict's reason
std::vector<std::string> Words(const std::string& text);
// The three words of a hood at `from`; false when they do not parse.
bool ParseHood(const std::vector<std::string>& w, size_t from, Hood& out);

// The chipType byte of a pile, -1 when it does not read.
int ChipTypeOf(void* pile);

// The drill's clock for its waits.
uint64_t Now();

// This process's peer-signal clock, started once on the first call; false (INVALID said) when the folder is unset.
bool Begun();

// The run decided: the peer word that ends the other half's waits, and the verdict under `tag`.
void Decide(const char* tag, int outcome, const char* fmt, ...);
inline constexpr int kPass = 0, kFail = 1, kInvalid = 2;
// True once the other peer's end word was read (its text is logged once).
bool EndedByPeer();

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::chipscrap_drill::detail
