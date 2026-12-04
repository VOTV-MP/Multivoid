// coop/dev/picture_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the picture drill's files share.
// picture_drill.cpp holds the arm, the verdict, the words, the piece reads and the tick; picture_drill_host.cpp the host's
// fixtures and judgements; picture_drill_client.cpp the client's walk, pick and judgements. Game thread only.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::picture_drill::detail {

inline constexpr const char* kTag = "picture";

enum class Arm : uint8_t { Off, Frame, Poster, Rug, Flag, Join, Forged, Record };

// The words of the DevDrillMarker lane (tag kPicture). Control words are below kControlMax; a data word has the high bit set
// and carries a piece: its host element id (16 bits) and a 15-bit hash of the name its host holds (0 for none).
inline constexpr uint32_t kEnded = 1;    // either peer: it said its verdict, the other stops
inline constexpr uint32_t kReady = 2;    // client to host: this client's join is over, go on
inline constexpr uint32_t kPicked = 3;   // client to host: the pick ran on the copy (its ask, if any, went before this)
inline constexpr uint32_t kForged = 4;   // client to host: the forged ask, or the forged record, is sent
inline constexpr uint32_t kAllSent = 5;  // host to client: the join arm's pieces are all named
inline constexpr uint32_t kControlMax = 16;
inline constexpr uint32_t kData = 0x80000000u;

inline constexpr float kSpawnAheadCm = 250.f;
inline constexpr float kForgedAwayCm = 2500.f;  // the forged arm's frame, behind the host's player
inline constexpr float kReachCm = 120.f;        // the client walks to within this of its copy (the lane's reach is 200)
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 60000;     // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kWalkBoundMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000;

// One piece kind of the drill: the class spawned and the names picked.
struct PieceKind {
    const wchar_t* cls;
    const wchar_t* pick;   // the client's pick in its arm
    const wchar_t* host;   // the host's own pick in the join and forged arms
};
const PieceKind& KindOf(Arm arm);
inline constexpr Arm kJoinPieces[] = {Arm::Frame, Arm::Poster, Arm::Rug, Arm::Flag};

Arm CurrentArm();
bool On();
bool IsHostRole();
void Fact(const char* fmt, ...);
// The verdicts: said once, the other peer told (`kEnded`), nothing after them runs.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
bool Ended();
void MarkBase();
uint32_t MarkersSince();
uint32_t MarkerToken(uint32_t k);
uint64_t Now();
bool PeerSaid(uint32_t word);
// The `n`th data word (0-based) the other peer sent in this life, or 0 before it came.
uint32_t DataWordAt(uint32_t n);
uint32_t DataCount();

uint32_t NameHash(const std::wstring& name);
uint32_t PieceWord(uint32_t eid, const std::wstring& name);
uint32_t EidOfWord(uint32_t word);
uint32_t HashOfWord(uint32_t word);

// The piece's `filename` as this peer holds it ("" for None). False when it does not read.
bool ReadName(void* piece, std::wstring& out);
// The live piece of prop element id `eid` here.
void* PieceOf(uint32_t eid);
uint32_t EidOf(void* piece);
// The piece's picker apply, called as the picker calls it with `name` picked (no texture: the rig has no custom files).
bool CallPick(void* piece, const std::wstring& name);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::picture_drill::detail
