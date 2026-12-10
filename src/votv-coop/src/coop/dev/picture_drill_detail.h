// coop/dev/picture_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the picture drill's files share.
// picture_drill.cpp holds the arm, the verdict, the words, the piece reads and the tick; picture_drill_host.cpp the host's
// states and judgements; picture_drill_client.cpp the client's walk, pick and judgements; picture_drill_fixtures.cpp the host's
// picture files. Game thread only.

#pragma once

#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::picture_drill::detail {

enum class Arm : uint8_t { Off, Frame, Poster, Rug, Flag, Ownpick, Join, Forged, Record };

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

// One piece kind of the drill: the class spawned and the name the host picks in the join and forged arms.
struct PieceKind {
    const wchar_t* cls;
    const wchar_t* host;
};
const PieceKind& KindOf(Arm arm);
inline constexpr Arm kJoinPieces[] = {Arm::Frame, Arm::Poster, Arm::Rug, Arm::Flag};

// The list a pick arm's pieces read (a frame spawned with dim 0 reads the H list).
ue_wrap::main_gamemode_pictures::List ListOfArm(Arm arm);

Arm CurrentArm();
// The pick arms (frame, poster, rug, flag): the host paints the piece the client picks on with picture 0 and a second piece of the
// kind with picture 1, so the client's pick of picture 1 is a picture the host shows.
bool IsPickArm();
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
// The piece's picker apply, called as the picker calls it with `name` picked.
bool CallPick(void* piece, const std::wstring& name);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

// ---- the host's picture files (picture_drill_fixtures.cpp) ----
namespace fixture {

inline constexpr int kPerList = 3;   // pictures 0..2 in each list the arm needs

// Picture `n` of this run: mvdrill_<process id>_<n>.png, the same in every list.
std::wstring Name(int n);

// The watch on the game's importAssets (a POST: the game cleared and refilled its lists). `ArmWatch` registers it; `WatchReady` settles
// it and says whether it is live. Posts() counts the POSTs seen: read it on a tick after the call that caused one.
void ArmWatch();
bool WatchReady();
uint32_t Posts();

// Writes picture 0..2 into the folder of each list (256 x 256 RGBA, a pattern of its own, made with miniz). False, said, when a
// folder or a file could not be made; what was written is removed by End.
bool Write(const std::vector<ue_wrap::main_gamemode_pictures::List>& lists);
// The game's importAssets, called on the host's gamemode. False when it did not run.
bool Import();
// Whether the game's list holds picture `n` after an import.
bool Listed(ue_wrap::main_gamemode_pictures::List list, int n);

// Removes the files this run wrote (those names, in those folders) and has the game import once more. Idempotent: a verdict, the
// other peer's verdict and a disconnect each call it.
void End();

}  // namespace fixture

}  // namespace coop::dev::picture_drill::detail
