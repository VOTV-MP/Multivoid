// coop/dev/picture_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the picture drill's files share.
// picture_drill.cpp holds the arm, the verdict, the words, the piece reads and the tick; picture_drill_host.cpp the host's
// states and judgements; picture_drill_client.cpp the client's walk, pick and judgements; picture_drill_shown.cpp the client's
// reading of what its copies show; picture_drill_fixtures.cpp the host's picture files. Game thread only.

#pragma once

#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::picture_drill::detail {

enum class Arm : uint8_t { Off, Frame, Poster, Rug, Flag, Ownpick, Cross, Join, Deny, Policyoff, Forged, Record };

// The words of the DevDrillMarker lane (tag kPicture). Control words are below kControlMax; a data word has the high bit set
// and carries a piece: its host element id (16 bits) and a 15-bit hash of the name its host holds (0 for none). An id word has
// bit 30 set (and bit 31 clear) and carries the first 30 bits of the id of the picture the host announced for the piece before it.
inline constexpr uint32_t kEnded = 1;    // either peer: it said its verdict, the other stops
inline constexpr uint32_t kReady = 2;    // client to host: this client's join is over, go on
inline constexpr uint32_t kPicked = 3;   // client to host: the pick ran on the copy (its ask, if any, went before this)
inline constexpr uint32_t kForged = 4;   // client to host: the forged ask, or the forged record, is sent
inline constexpr uint32_t kAllSent = 5;  // host to client: the pieces are all named
inline constexpr uint32_t kRowSeen = 6;  // client to host (deny): picture 0's row is in the table and its Want is parked
inline constexpr uint32_t kRetired = 7;  // host to client (deny): picture 1 is shown, picture 0 is no longer kept
inline constexpr uint32_t kServed = 8;   // host to client (deny): the host decided its answer to picture 0's Want
inline constexpr uint32_t kControlMax = 16;
inline constexpr uint32_t kData = 0x80000000u;
inline constexpr uint32_t kIdWord = 0x40000000u;

inline constexpr float kSpawnAheadCm = 250.f;
inline constexpr float kForgedAwayCm = 2500.f;  // the forged arm's frame, behind the host's player
inline constexpr float kReachCm = 120.f;        // the client walks to within this of its copy (the lane's reach is 200)
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 60000;     // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kWalkBoundMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000;

// One piece kind of the drill: the class spawned and the name the host picks in the forged and record arms.
struct PieceKind {
    const wchar_t* cls;
    const wchar_t* host;
};
const PieceKind& KindOf(Arm arm);
// The frame class of size `dim` (0 h, 1 s, 2 v, 3 t): a frame's size is its class, never a value written on an instance.
const PieceKind& FrameKind(int dim);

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
// The arm's first check on either peer: the world's custom content rule is on (a flag's and a frame's own paint refuse to run
// without it). False after it said INVALID (off, or unread), true when the arm may go on.
bool RuleOn();
void MarkBase();
uint32_t MarkersSince();
uint32_t MarkerToken(uint32_t k);
uint64_t Now();
bool PeerSaid(uint32_t word);
// The `n`th data word (0-based) the other peer sent in this life, or 0 before it came.
uint32_t DataWordAt(uint32_t n);
uint32_t DataCount();
// The `n`th id word the other peer sent in this life, or 0 before it came; the id bits of a picture; whether a word carries them.
uint32_t IdWordAt(uint32_t n);
uint32_t IdBitsOf(const std::array<uint8_t, 32>& id);
bool IdMatches(uint32_t word, const std::array<uint8_t, 32>& id);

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
// The host's end, on every verdict and on a disconnect: the pieces it spawned are destroyed first, then its picture files are
// removed and the game imports once more, so no piece names a file that is gone. Idempotent.
void HostEnd();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

// ---- the client's reading of what its copies show (picture_drill_shown.cpp) ----

// Whether a copy shows the texture the store holds for a row: Wait until the picture is held and the gate's repaint of it has run,
// then Yes, or No with `why` said.
enum class Shows : uint8_t { Wait, Yes, No };
// The list the copy's kind reads (a frame's by its own size). False when it does not read.
bool ListOfCopy(void* copy, uint8_t& list);
// `id` is the host's id for the name the copy holds, as this client's table has it.
Shows ShowsHeld(void* copy, const std::array<uint8_t, 32>& id, char (&why)[160]);
// The cross and join arms' verdict over the `count` pieces the host named, decided where a picture lands: each tick until it says.
void JudgePieces(uint32_t count);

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

// Removes the files this run wrote (those names, in those folders) and has the game import once more. Idempotent: called by
// HostEnd only, after the pieces are destroyed.
void End();

}  // namespace fixture

}  // namespace coop::dev::picture_drill::detail
