// coop/dev/picture_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the picture drill's files share.
// picture_drill.cpp holds the arm, the verdict, the words, the piece reads and the tick; picture_drill_host.cpp the host's
// states and judgements; picture_drill_client.cpp the client's walk, pick and judgements; picture_drill_shown.cpp the client's
// reading of what its copies show, decided at the POST of each copy's paint; picture_drill_twolife.cpp the client's half of the
// arms that come back to a server; picture_drill_clear.cpp the cached arm's press of Settings' Clear;
// picture_drill_consent.cpp the client's half of the consent arms (its clicks are picture_drill_clear.cpp's press);
// picture_drill_fixtures.cpp the host's picture files; picture_drill_pixels.cpp the client's check of a landed picture's pixels
// against them.
// content_button_drill.cpp makes its host offer a picture with the same files, frame spawn and pick.
// Game thread only.

#pragma once

#include "coop/custom_picture/custom_picture_dev.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/core/types.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::picture_drill::detail {

enum class Arm : uint8_t { Off, Frame, Poster, Rug, Flag, Ownpick, Cross, Join, Deny, Policyoff, Forged, Record, Hostrefresh, Clientrefresh, Hostile,
                           RecordClient, Birth, Rejoin, Cached, Damaged, Several, Later, Click, Remember, Nothing, Kept, No };

// The words of the DevDrillMarker lane (tag kPicture). Control words are below kControlMax; a data word has the high bit set
// and carries a piece: its host element id (16 bits) and a 15-bit hash of the name its host holds (0 for none). An id word has
// bit 30 set (and bit 31 clear) and carries the first 30 bits of the id of the picture the host announced for the piece before it.
inline constexpr uint32_t kEnded = 1;    // either peer: it said its verdict, the other stops
inline constexpr uint32_t kReady = 2;    // client to host: this client's join is over, go on
inline constexpr uint32_t kPicked = 3;   // client to host: the pick ran on the copy (its ask, if any, went before this)
inline constexpr uint32_t kForged = 4;   // client to host: the forged ask, or the forged record, is sent
inline constexpr uint32_t kAllSent = 5;  // host to client: the pieces are all named
inline constexpr uint32_t kRowSeen = 6;  // client to host (deny; several, later): a picture's row is in the table (deny: 0's)
inline constexpr uint32_t kRetired = 7;  // host to client (deny): picture 1 is shown, picture 0 is no longer kept
inline constexpr uint32_t kServed = 8;   // host to client (deny): the host decided its answer to picture 0's Want
inline constexpr uint32_t kShown = 9;      // client to host (the refresh arms): the copy shows the held texture of picture 0
inline constexpr uint32_t kKept = 10;      // client to host (the two-life arms, kept, remember): its first life is over, kill it
inline constexpr uint32_t kRefreshed = 11; // host to client (the refresh arms): the piece word and the id word of the refreshed picture are sent
inline constexpr uint32_t kPiecesIn = 12;  // client to host (hostile, ids): every forged-name piece's copy has been through the gate
inline constexpr uint32_t kBound = 13;     // client to host (birth): its copy of the host's new piece is here
inline constexpr uint32_t kRecordSent = 14;  // host to client (record_client): the blank record is sent to the client's copy
inline constexpr uint32_t kHang = 15;       // client to host (the consent arms): hang the fourth picture now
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
// A piece of kind `k` spawned at `at` as a custom one (its `custom` flag set before its begin play); null when it did not spawn.
void* SpawnPiece(const PieceKind& k, const ue_wrap::FVector& at);
// The class the game's own placement of a poster makes (poster_c_C): the wall piece the cross arm paints.
const PieceKind& WallKind();

// The list a pick arm's pieces read (a frame spawned with dim 0 reads the H list).
ue_wrap::main_gamemode_pictures::List ListOfArm(Arm arm);

Arm CurrentArm();
// The pick arms (frame, poster, rug, flag): the host paints the piece the client picks on with picture 0 and a second piece of the
// kind with picture 1, so the client's pick of picture 1 is a picture the host shows.
bool IsPickArm();
// The arms whose two pieces take picture 0 and 1: the pick arms and the forged arm (its far frame holds picture 0, and the request
// names picture 1 by its real id prefix).
bool UsesTwoPictures();
// The refresh pair: hostrefresh (the host rewrites picture 0's file and imports) and clientrefresh (the client holds a second picture no piece shows, then imports).
bool IsRefreshArm();
// The arms that come back to a server (rejoin, cached, damaged): the client is killed once its store keeps the host's three
// pictures and a new process joins the same host.
bool IsTwoLifeArm();
// The consent arms (several..no, picture_drill_consent.cpp): three pieces painted before the client joins, a fourth on kHang.
bool IsConsentArm();
// 1, or 2 for the client that came back (the row picture_drill_life).
int Life();
bool On();
bool IsHostRole();
void Fact(const char* fmt, ...);
// The verdicts: said once, the other peer told (`kEnded`), nothing after them runs.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
bool Ended();
// The arm's first check on either peer, once this peer's world has settled (the host's, or the client's join over): the world's
// custom content rule is on (a flag's and a frame's own paint refuse to run without it). A read before the world settled is not
// taken: false with no verdict, asked again next tick. False after it said INVALID (off, or unread once settled), true when the
// arm may go on.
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
// The live piece of element id `eid` here: a prop, or a building piece (a placed poster).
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

// ---- the consent arms, the client's half (picture_drill_consent.cpp) ----

// The client's tick in a consent arm, and its end on every verdict path (what the arm remembered of the host is forgotten).
void ConsentClientTick(coop::net::Session& s);
void ConsentEnd();

// ---- the hostile arm (picture_drill_hostile.cpp): the host forges the one thing the picture_forge knob names ----

enum class Forge : uint8_t { Off, Begin, Wrongid, Ihdr, Bomb, Filter, Rows, Ids };
Forge CurrentForge();
const char* ForgeName(Forge f);
// The client's start: its watcher on the lane's events, live before it tells the host it is ready.
void HostileArm();
// The client's tick after that: the ids arm waits for its forged-name pieces and tells the host; every verdict is said at a lane
// event (HostileArm's watcher), and only the bound (INVALID) runs here.
void HostileTick(coop::net::Session& s);

// The row of picture `n` of the host's run in `list` on this client: the host's name for it is mvdrill_<its process id>_<n>.png.
bool FixtureRow(uint8_t list, int n, coop::custom_picture::dev::Row& out);

// ---- the two-life arms, the client's half (picture_drill_twolife.cpp) ----

// Each tick from the client's start: the time of the first row, for the line of how long the pictures took.
void TwoLifeSeeRows();
uint64_t FirstRowAt();   // 0 before a row came
// The arm's tick once the paint judgement has begun. True when nothing is left to do but wait: the first life said the line it
// is killed on, or the verdict is said.
bool TwoLifeTick(coop::net::Session& s);
// The second life: every copy shows its picture and the counts are as the arm says. PASS now, except in cached, which first
// presses Settings' Clear.
void TwoLifeAllShown();
// The client's end on every verdict path: the damaged arm removes the file it damaged, and the pointer is given back.
void TwoLifeEnd();

// ---- a posted click on this client's screen (picture_drill_clear.cpp) ----

// Before each new press.
void PressBegin();
// True once the click on `widget` has been handled to its end (`widget` may be gone once the button is up); a press that
// cannot be made ends the arm INVALID. Needs drill_cursor on.
bool Press(void* widget, const char* what);

// ---- the cached arm's last step (picture_drill_clear.cpp) ----

// Settings' Clear is pressed and confirmed: PASS once the store and its folder hold no file. ClearEnd gives the pointer back.
void ClearBegin();
void ClearTick();
void ClearEnd();

// ---- the client's reading of what its copies show (picture_drill_shown.cpp) ----

// The list the copy's kind reads (a frame's by its own size). False when it does not read.
bool ListOfCopy(void* copy, uint8_t& list);
// The watch on the family's writes on this client's copies (prop_act_state's write seam): each write of a name is kept with the
// copy it reached and whether its row was here. Arm it before the client tells the host it is ready.
void ArmWriteWatch();
// The last name the family wrote onto `copy`, in `name`; false when none was written. The verdicts that name the copy's own name
// arriving anchor on it, so nothing is judged before it.
bool WroteName(void* copy, std::wstring& name);
// The cross, join and refresh arms' judgement is the event of a copy's paint: a script-gate POST watch on the six paint rows. ArmPaintWatch
// registers it (once); PaintWatchReady says it is live. Both before the client tells the host it is ready.
void ArmPaintWatch();
bool PaintWatchReady();
// The host's words are all here (kAllSent): the pieces it named are judged once for what they show now (a copy already painted
// with its picture held says Yes, never a FAIL), and each later paint of one is judged at its POST: FAIL there, and only there, for
// a held picture's piece painted with another texture. PASS at the POST that shows the last piece's, once the pixels of each
// shown piece are judged (PixelsRight).
void JudgeBegin();
// Each tick: once every piece shows its picture, what waits for the pixels is judged again; else the bound, INVALID when a
// picture never landed on its copy.
void JudgeTick();
// The refresh arms judge twice. The first look is done when the one piece shows the texture its store holds and its pixels are
// judged (no verdict is said then; a two-life arm's first look is the same, over its three pieces).
// The second look (JudgeSecond, once the host's kRefreshed has come) judges the piece against the piece word and the id word the host
// sent after its refresh: PASS at the POST that shows the texture the store holds for that id, FAIL at one that shows another after
// the id landed. In clientrefresh the second look says no PASS: SecondLookDone says the piece shows the texture its store holds for the
// announced id with its pixels judged, and the client's tick goes on to its own import and the check of the held picture no piece
// shows.
bool FirstLookDone();
void JudgeSecond();
bool SecondLookDone();
// The two-life arms' second life: its counts are decided, so the PASS may follow, at once or at the last piece's paint.
void JudgeDecided();
// When the last piece was first seen to show its picture; 0 before any did.
uint64_t LastShownAt();

// ---- the pixels of a landed picture (picture_drill_pixels.cpp) ----

// The file this client's store kept for `row` against the fixture of its name, `variant` 0 or the rewritten 1. True: every
// texel is right and the arm goes on (also when the store keeps nothing, with no line). False: the file is not written yet,
// so ask again on a later tick (the arm's PASS is held meanwhile), or a verdict was said (FAIL at a wrong texel, INVALID when
// the file never comes).
bool PixelsRight(const coop::custom_picture::dev::Row& row, int variant);

// ---- the host's picture files (picture_drill_fixtures.cpp) ----
namespace fixture {

inline constexpr int kPerList = 3;   // pictures 0..2 in each list the arm needs
inline constexpr int32_t kSide = 256;   // a fixture's width and height

// The pixels of picture `n` of `list`, kSide x kSide of R, G, B, A: a see-through border with a colour of its own, four bands
// of alpha inside, and the inside's colours shifted by `salt`, the writing host's SaltOf(process id). Variant 1 is the file
// written again with another pattern.
std::vector<uint8_t> Pixels(ue_wrap::main_gamemode_pictures::List list, int n, int variant, uint32_t salt);
uint32_t SaltOf(uint32_t processId);

// Picture `n` of this run: mvdrill_<process id>_<n>.png, the same in every list.
std::wstring Name(int n);

// The watch on the game's importAssets (a POST: the game cleared and refilled its lists). `ArmWatch` registers it; `WatchReady` settles
// it and says whether it is live. Posts() counts the POSTs seen: read it on a tick after the call that caused one.
void ArmWatch();
bool WatchReady();
uint32_t Posts();

// Writes picture 0..2 into the folder of each list under `root`, the rig's asset folder (Pixels as a PNG, made
// with miniz); first it removes the `mvdrill_*.png` a killed run left in every list's folder there. False, said, when a folder or a
// file could not be made; what was written is removed by End.
bool Write(const std::wstring& root, const std::vector<ue_wrap::main_gamemode_pictures::List>& lists);
// Writes picture `n`, one Write did not make, into `list`'s folder under `root`; removed by End. False, said, when it could not be.
bool Add(const std::wstring& root, ue_wrap::main_gamemode_pictures::List list, int n);
// Writes picture `n` again into each list's folder under `root`, with another pattern (the same name, other bytes): the files Write
// made, removed by End. False, said, when a file could not be written.
bool Rewrite(const std::wstring& root, const std::vector<ue_wrap::main_gamemode_pictures::List>& lists, int n);
// The game's importAssets, called on this peer's gamemode. False when it did not run.
bool Import();
// Whether the game's list holds picture `n` after an import.
bool Listed(ue_wrap::main_gamemode_pictures::List list, int n);

// Removes the files this run wrote (those names, in those folders) and the folders it made when they are empty, and has the game
// import once more. Idempotent: called by HostEnd only, after the pieces are destroyed.
void End();

}  // namespace fixture

}  // namespace coop::dev::picture_drill::detail
