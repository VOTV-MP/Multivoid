// coop/dev/content_proof_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the content drill's files share.
// content_proof.cpp holds the arm, the verdict, the markers and the observed events; content_proof_board.cpp the boards, the pen
// and the readback; content_proof_client.cpp the clients' commands and reports; content_proof_host*.cpp the host's judging of each
// leg; content_proof_forge.cpp the hostile bytes; content_proof_noise.cpp the dense board's picture; content_proof_hostile.cpp
// and content_proof_share.cpp their legs. Game thread.
//
// ONE JUDGE: the host says the verdict. A client executes the host's commands (a pen-down, a stroke, a forged picture) and
// reports every named event of its own lane as a marker; the host's own events and the reports arrive at the judge in the same
// shape (Ev), in the order they happened on each side. A report's CRC follows its marker as a second one.

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::content_proof::detail {

using Key = coop::object_content::Key;

inline constexpr const char* kTag = "content";
inline constexpr int kMaxBoards = 4;
// A wait that ends on no event says INVALID after this since the last event; a joiner's launch has the longer one.
inline constexpr uint64_t kBoundMs = 180000;
inline constexpr uint64_t kJoinBoundMs = 900000;
// The frames a board is given after a picture lands on it before it is read (the lane's own settle).
inline constexpr int kSettleFrames = 5;
// The frames a read waits for its board to stand on this peer: a joiner's picture can land while the join's replay has yet to
// spawn the paper it belongs to (a save of thousands of props), and the read then follows the birth, settled again.
inline constexpr int kBirthWaitFrames = 1800;

enum class Leg : uint8_t { Off, Board, Claim, Cross, ClaimJoin, Handoff, Cap, Share, Hostile, PaperDraw, PaperHost, PaperJoin, PaperJoinOpen,
                          PaperForced, PaperStale, PaperNew };
enum class Arm : uint8_t { Off, NonHolder, Ihdr, Interlace, Trailing, Ancillary, Grammar, SecondBoard, Decode, Revoked, Reach };
Leg CurrentLeg();
Arm CurrentArm();
bool On();
bool IsHost();
// The clients a leg needs world-ready before it begins (the joiner of claimjoin comes later; the share's second client is on its first join).
int ClientsNeeded();

// ---- the words ----

enum Code : uint8_t {
    // host to client
    CmdBoard = 1,    // k: board k's key follows (two raw words). The client answers PKnown when it has the board.
    CmdDown,         // k: the pen goes down on board k
    CmdUp,           // k: the pen comes up; aux > 0: and board k is inked with that variant a tick later
    CmdStroke,       // k, aux: pen-down, pen-up and ink aux, a tick apart
    CmdArmFree,      // k: the pen goes down on the first tick after this peer hears board k's claim freed
    CmdForge,        // k, aux = Arm: send the host the picture that arm names
    CmdEnd,          // the host said its verdict: stop
    CmdLoad,         // the share leg's fan-out runs on the host: the client says so (the rig's rejoin marker, read in its log)
    CmdFar,          // the client goes to the base bed, far from the boards (the game's teleport), and says PMoved when it stands there
    CmdPaperInk,     // k, aux: the paper is inked with that variant on the open screen (the screen was opened by CmdDown)
    CmdPaperClose,   // k: the paper's screen is closed the way a spent pencil closes it
    CmdPaperNew,     // k: the client's pencil makes a paper of the host's sheet; it answers PNewPaper
    // reports of a peer (who = its slot; 0 the host's own lane)
    PKnown = 20,     // k: the board resolves here
    PVariant,        // aux: 1 when claims_ignore_end is set on this client
    PGranted,        // k: the lane's pen-down holds the claim as this peer's table has it
    PCancelled,      // k, aux: kCancelHolder or kCancelGate
    PRan,            // k, aux: the holder this peer's table named (0xFF none), when the pen-down passed
    PForced,         // k, aux: a Force code, rev: the host's refusal reason
    PApplied,        // k, rev, aux, crc: a picture landed and the board read back after the settle (a client's copy)
    PBytes,          // k, rev, crc: the bytes of that picture as they came
    PCaptured,       // k, crc: this peer's own capture, to send
    PSendEnded,      // k, aux: its send ended, 1 applied
    PFreed,          // k, aux: the claim table heard board k freed; the slot that held it
    PMirrored,       // k, aux: the claim table was told that slot holds board k
    PEndedHere,      // k: the host ended this peer's claim after its bound
    PRefusedHere,    // k, aux: the host refused this peer's claim for that reason
    PUpDone,         // k, aux: a pen-up ran; 1 when the lane armed a picture
    PForgeEnd,       // aux: the bulk transfer's reason the forged send ended for; rev: 1 when the host applied it
    PInvalid,        // this client cannot go on (its own [CONTENT-DRILL] line says why)
    PCopyEnded,      // k: a copy of the host's picture ended without applying (its gate is settled)
    PRowHeld,        // k: a claim row of board k was held back from this peer's mirror (content_hold_claim_rows_ms took)
    PCopyHeld,       // k: the host's picture of board k was held back from its apply (content_hold_copy_ms took)
    PMoved,          // this client stands at the bed anchor now (CmdFar done)
    PInked,          // k: the paper's screen took its ink (the stroke ran)
    PNoInk,          // k: the lane read the paper back as its screen opened: nothing was drawn, nothing is sent
    PNewPaper,       // k: the paper this client's pencil made; its key follows (two raw words)
    PUnsent,         // k: the claim ended before the drawing was sent
    // events of the host's own (who = 0)
    HApplied = 50,   // k, rev, slot = author, crc: the host applied a picture and read its board back after the settle
    HRead,           // k, rev = the judge's tag, crc: a read of the host's board the judge asked for
    HLanded,         // slot = author, rev: the host applied a picture (at once; HApplied follows with the board's CRC after the settle)
    HRefused,        // k, slot, aux: a Refuse code
    HStruck,         // slot, rev: the count, aux: a Strike code
    HKicked,         // slot
    HStream,         // k, slot, rev, crc: a picture of the board was handed to slot's connection (crc of its bytes)
    HOwed,           // k, slot, rev
    HDrained,        // slot
    HJoinCut,        // slot
    CGranted = 70,   // k, slot: the host's claim table granted board k to slot
    CFreed,          // k, slot
    CRefused,        // k, slot, aux: claim_refusal code
    CEndAsked,       // k, slot
    CCapFired,       // k, slot
    CBound,          // k, slot: the host ended slot's claim after its bound
};

struct Ev {
    uint8_t code = 0;
    uint8_t who = 0;       // the peer that said it
    int k = -1;
    uint32_t rev = 0;
    uint32_t aux = 0;
    int slot = -1;
    uint32_t crc = 0;
    Key key = 0;           // CmdBoard and PNewPaper only
};

// ---- the drill (content_proof.cpp) ----

void Fact(const char* fmt, ...);
// The host's verdicts: said once, the clients told, nothing after them runs. A client says only INVALID.
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Ended();
// A client's drill stops at the host's word.
void StopNow();
uint64_t Now();
// Queue an event of this peer for the next tick (the observers and the scripts call it).
void Emit(const Ev& e);
// The words. Host: to one slot. Client: to the host. A CRC or a key follows as raw words.
bool SendCmd(coop::net::Session& s, int toSlot, Code c, int k, uint32_t aux = 0);
bool SendKey(coop::net::Session& s, int toSlot, int k, Key key);
bool Report(coop::net::Session& s, const Ev& e);
// A read of board k after the settle, answered as the judge's `code` (HRead, HApplied) or a client's report.
void ScheduleRead(const Ev& why);
// The host's judge, and a client's executor, are given every event in order.
void HostJudge(coop::net::Session& s, const Ev& e);
void HostTick(coop::net::Session& s);
// The drill's own set-up words (a client knows a board, its variant): true when consumed. Whether the leg runs.
bool PrepEvent(const Ev& e);
bool Running();
bool ClientIgnoresEnd();
void LegsTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientCommand(coop::net::Session& s, const Ev& e);
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();
void NewLife();

// ---- the boards, the pen, the readback (content_proof_board.cpp) ----

void SetKey(int k, Key key);
Key KeyOfBoard(int k);
int BoardOfKey(Key key);
void* SurfaceOfBoard(int k);
// HOST: spawn n boards round the camera and the pen; true when all stand. Then every board's key is read once each is ready.
bool SpawnBoards(int n);
// HOST: every spawned board has its surface, its render target and its lane key (set with SetKey).
bool BoardsKnown(int n);
bool EnsurePen();
bool PenDown(int k);
bool PenUp(int k);
bool CanvasOpenOn(int k);
// One deterministic segment drawn on the board by our own canvas; variants differ in the row they run along. `many` draws
// that many rows of random width instead, for a picture that does not compress to nothing.
bool Ink(int k, int variant);
// With content_dense_boards set, the board takes a picture of random pixels (NoisePng) instead of the rows, so its capture is
// near the PNG bound whatever `rows` says.
bool InkMany(int k, int rows);
// A w x h RGBA PNG of random pixels from `seed`, in the layout the lane accepts (IHDR, one IDAT of stored blocks, IEND).
bool NoisePng(int w, int h, uint32_t seed, std::vector<uint8_t>& out);
// Why the last ink that returned false did: the call that failed. The pen is primed (one segment on a scratch target) before a
// peer's first pen-down or ink, once, and a Fact line says how it went.
const char* InkWhy();
// The board read back as the game's own encoder writes it, and the CRC of any bytes.
bool Readback(int k, std::vector<uint8_t>& png);
uint32_t CrcOf(const uint8_t* bytes, size_t len);
// Steps queued for a board, one run each tick: pen-down, pen-up, ink. A pen-up or an ink whose board has no open canvas
// (the pen-down was cancelled or forced out) ends the rest of that board's steps.
enum class Op : uint8_t { Down, Up, Ink };
void QueueStep(Op op, int k, int variant);
void RunSteps();
void ClearSteps();

// ---- the papers (content_proof_paper.cpp) ----

// Whether the leg works on drawable papers (the board functions above then name a paper and its screen, not a board and its pen).
bool PaperLeg();
void* PaperOfBoard(int k);
// HOST: spawn n papers and the pencil; true when all stand. PapersKnown: each has its lane key and render target (set with SetKey).
bool SpawnPapers(int n);
bool PapersKnown(int n);
// The game's own verbs on paper k: open its screen, the screen is open, one stroke on it, close it (the order a spent pencil does).
bool PaperOpen(int k);
bool PaperOpenOn(int k);
bool PaperStroke(int k, int variant);
bool PaperClose(int k);
// CLIENT: the pencil's own use on the host's sheet, as a player's click with it runs. 0: the sheet is not here yet; -1: a call did not
// run; 1: board k is the paper it made.
int PaperMake(int k);
// HOST: what is wrong with the paper a client made (board k) as this world holds it, null when nothing is.
const char* NewPaperWrong(int k);
// The paper's render target as the lane's own encoder writes it.
bool PaperReadback(int k, std::vector<uint8_t>& png);
// The paper legs' script and judge (content_proof_host_legs.cpp).
void PaperBegin(coop::net::Session& s);
void PaperJudge(coop::net::Session& s, const Ev& e);
void PaperTick(coop::net::Session& s);
void PaperReset();
// HOST: the slot of the peer whose first report (its variant word) came last: a joiner's world is up; 0 when none came.
int VariantSlot();

// ---- the hostile bytes (content_proof_forge.cpp) ----

// The picture `arm` sends from a valid capture `base`: the valid bytes themselves for NonHolder, Revoked and Reach.
std::vector<uint8_t> Forged(Arm arm, const std::vector<uint8_t>& base);

// ---- the legs ----

void LegsBegin(coop::net::Session& s);        // content_proof_host_legs.cpp: the first step of the leg, once every board is known
void HostLegJudge(coop::net::Session& s, const Ev& e);    // board, claim, cross, claimjoin, handoff, cap
void LegsReset();
void HostileBegin(coop::net::Session& s);
void HostileJudge(coop::net::Session& s, const Ev& e);
void HostileReset();
// The host's tick of the reach arm: the lane's view of the moved client is waited on, then the claim is tried.
void HostileTick(coop::net::Session& s);
void ClientForge(coop::net::Session& s, int k, Arm arm);
// CLIENT: CmdFar. The game's own teleport onto the base bed's checked stand; ClientFarTick says PMoved once the body reads there.
void ClientGoFar(coop::net::Session& s);
void ClientFarTick(coop::net::Session& s);
// The client sends its forged pictures one at a time, the next on the previous one's end.
void ForgeTick(coop::net::Session& s);
// A client's own lane event: reported to the host, and the pen-down an armed board waits for.
void ClientOwnEvent(coop::net::Session& s, const Ev& e);
void ShareArm();                                // the Save timing observer, from the first tick of the host
void ShareEvent(const Ev& e);
void ShareTick(coop::net::Session& s);          // the share leg's host side after its boards stand
void ShareReset();

}  // namespace coop::dev::content_proof::detail
