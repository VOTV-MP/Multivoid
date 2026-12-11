// coop/object_content/content_detail.h -- the lane's files talk to each other through this header and no other: the
// shared types, and each file's calls into the others. Private to coop/object_content (the public face is content.h and
// content_adapter.h): no file outside the lane includes it. Everything here is game thread unless a member says otherwise.
//
//   content_state   the revisions the host numbers, the join snapshots, the host's cached capture and its pacing, and a
//                   client's announced and applied revisions with the gate they make
//   content_budget  the host's egress bound for the lane
//   content_join    the host's per-peer send sets, and a client's held copies (parking)
//   content_send    this peer's armed writes and the stream to the host
//   content_sink    the Picture type's sink: admit, walk, judge, apply, and the strikes

#pragma once

#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/object_content/content.h"
#include "coop/player/slot_count.h"  // kMaxPeers

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::object_content::detail {

namespace B = coop::net::bulk;

// An object of a kind, as the lane's tables name it.
struct BoardKey {
    Kind kind = 0;
    Key  key = 0;
    bool operator==(const BoardKey& o) const { return kind == o.kind && key == o.key; }
};
struct BoardKeyHash {
    size_t operator()(const BoardKey& b) const {
        return static_cast<size_t>(b.key * 0x9E3779B97F4A7C15ull) ^ (static_cast<size_t>(b.kind) << 48);
    }
};

// One copy of an object's picture on its way to an object: the bytes the host sent (a client), or a client's picture the
// host has judged (the host). `src` is the author's slot on the host, -1 on a client. `gen` is that slot's occupancy
// generation at the Begin: a stale one is a successor's, and counts nothing against it.
struct Copy {
    BoardKey      board;
    uint32_t      rev = 0;
    B::BytesPtr   bytes;     // the wire bytes; null when the kind's format decoded them (then `decoded` is all the apply reads)
    DecodedPtr    decoded;  // what the kind's format decoded off the game thread (null for a kind that decodes at the apply)
    Expected      expected;  // what the stream was admitted for (unset for a kind with no content name)
    int           src = -1;
    uint32_t      gen = 0;
    ObjectFacts   admitted;  // the object's facts when the stream was admitted (the host judges the object against them)
};

// The refusals of a lane that are free (tallied, never a strike): said once per window, with each sender's count.
void Refused(int slot, const char* why);

// Serial arithmetic on revisions (RFC 1982): a wrap is harmless.
inline bool Newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

// The installed session; null before Install. Role: the host numbers revisions and judges.
coop::net::Session* Sess();
bool IsHost();

// ---- content_state ----
namespace state {

uint32_t Revision(BoardKey b);
// The host applied a picture of the board: its revision moves on, the cached capture is stale.
uint32_t Bump(BoardKey b);

// The join snapshots: `{board -> revision}` as the host's tables stand at a cut, kept per joiner.
struct Owed {
    BoardKey board;
    uint32_t rev = 0;
};
void SnapshotFor(int slot);
void SnapshotFromDisk(int slot);
void RecordDiskSnapshot();
void ForgetSnapshot(int slot);
// Every board whose revision is newer than the slot's snapshot (the disk snapshot when it has none).
void OwedTo(int slot, std::vector<Owed>& out);

// The host's picture of a board: the cache while it is the board's current revision, else a capture of the live object,
// at most once per kBoardIntervalMs. `NoObject`: the board resolves to nothing; `Soon`: a capture is not due yet.
enum class Got : uint8_t { Ok, Soon, NoObject };
struct Picture {
    B::BytesPtr bytes;
    uint32_t    rev = 0;
};
Got Capture(BoardKey b, uint64_t nowMs, Picture& out);
// A kind that numbers its own stream (Adapter::streamRev) is never NoObject for a board it cannot capture yet (the object is not resolved,
// or its capture failed): that is Soon, and the entry stays queued; a failed capture is tried again after kBoardIntervalMs, never per tick.
// The size of such a board's last capture, 0 before one: the budget is asked with it BEFORE a capture is paid for, never after.
size_t StreamedBytes(BoardKey b);
// The host drew on the board itself: the capture it took is the cache, at the revision it numbered.
void Cache(BoardKey b, B::BytesPtr bytes, uint32_t rev, uint64_t nowMs);

// A picture of the board was applied on the host and its fan-out is owed, trailing; `author` is the slot to leave out of
// it (its board IS the host's), -1 for the host's own.
void MarkChanged(BoardKey b, int author);
struct Due {
    BoardKey board;
    int      except = -1;
};
void TakeDue(uint64_t nowMs, int peers, std::vector<Due>& out);

// A client's side of the revision: what the host announced, what this peer applied, and the gate they make.
void NoteAnnounced(BoardKey b, uint32_t rev, uint8_t endingSlot, uint8_t mySlot, uint64_t nowMs);
void NoteApplied(BoardKey b, uint32_t rev);
// Whether the host announced revision `rev` of the board or a newer one (the order a picture waits for); and whether it
// announced one strictly newer than `rev` (a picture of `rev` waiting for its announce is then superseded).
bool Heard(BoardKey b, uint32_t rev);
bool AnnouncedNewerThan(BoardKey b, uint32_t rev);
// The board is gone: what this peer heard of it goes (a row that holds the host's own numbers keeps those).
void Forget(BoardKey b);
// The rows that hold only an announce are at most this many, the oldest dropped: a host cannot grow the table by naming keys.
inline constexpr size_t kAnnounceRowsMax = 256;
size_t RowCount();
// Every fate of a board's copy that is not its applying: the gate opens to what was announced.
void Settle(BoardKey b);
bool GateBlocked(BoardKey b, uint64_t nowMs, int peers);

void Clear();

}  // namespace state

// ---- content_budget ----
namespace budget {

// The lane's fraction of the links' delivery: half, or one sixth while a joiner's Save streams (a Save that keeps 5/6 of
// the link takes 1 / (5/6) = 1.2 times as long: the joiner's 20%).
inline constexpr int64_t kIdleDivisor = 2;
inline constexpr int64_t kSaveStreamingDivisor = 6;
int64_t CapBps(int64_t goodputSumBps, bool saveStreaming);
// The floor under it, in the same proportion: a quiet session can start, and a Save in flight is not handed over to it.
int64_t FloorBps(bool saveStreaming);
// The lane's host egress bound, bytes a second: CapBps of what the host's links deliver together, less the lane's own
// bytes of the last two seconds, floored so a quiet session can start.
int64_t Bps(uint64_t nowMs);
// Whether a picture of `bytes` of the board, from author `src`, may start now; and the charge once it has. A push-back (the
// host's board sent to the one peer whose picture or claim it refused) is charged to that peer's own share and does not
// mark the board busy: it is a repair to one peer, not a fan-out the board's other peers wait behind.
bool Allows(uint64_t nowMs, BoardKey b, int src, size_t bytes);
void Spend(uint64_t nowMs, BoardKey b, int src, size_t bytes, bool markBoard);
// The least gap between two fan-outs of a board of `bytes` to `peers` peers.
uint64_t FanoutIntervalMs(uint64_t nowMs, size_t bytes, int peers);
void Clear();

}  // namespace budget

// ---- content_join ----
namespace join {

// HOST: the board's picture to `slot`, in its send set (a newer entry of the same board replaces a queued one). `src` is the
// slot whose share of the budget it is charged to; `pushBack` marks the answer to that slot's own refused picture or claim.
void Enqueue(int slot, BoardKey b, int src, bool pushBack = false);
// HOST: to every slot ready for it but `except`.
void FanOut(BoardKey b, int except, int src);
void Pump(uint64_t nowMs);
// Whether slot's send set is empty and no stream of it is on its way.
bool Idle(int slot);
void ClearSlot(int slot);

// CLIENT: a copy that cannot apply yet is held, at most kHeldMax of them and kHeldMaxBytes, the oldest dropped; each applies
// when its object is born (a listener event), its kind learns its key (OnObjectKnown), its canvas closes, or the host's
// announce of its revision arrives (WaitAnnounce: the claim rows the host sent before it are mirrored by then). A copy that
// waits for an announce longer than kAnnounceWaitMs is dropped and never applied.
enum class Why : uint8_t { NoObject, CanvasOpen, WaitAnnounce };
inline constexpr size_t kHeldMax = 64;
inline constexpr size_t kHeldMaxBytes = 16u * 1024u * 1024u;
inline constexpr uint64_t kAnnounceWaitMs = 16'000;   // the gate's liveness bound (section 3 of the lane's sheet)
void Hold(const Copy& c, Why why);
// An object of class `cls` was born: a held copy of a kind that owns the class may land.
void NoteBirth(void* cls);
// A kind's registry learned the object `b` names, so it resolves now: a copy held for it, for want of the object, may land on
// the next TickHeld. Only a flag is set (the call may come from inside a resolve).
void NoteKnown(BoardKey b);
// The host's announce for the board was heard: a copy of it held for that may land on the next TickHeld. Only a flag is set
// (the call comes from inside the claim dispatch).
void NoteAnnounce(BoardKey b);
void TickHeld(uint64_t nowMs);
void CanvasClosed(BoardKey b);
// The board is gone: its held copy is dropped without opening the gate.
void DropHeldOf(BoardKey b);
void ClearHeld();
// The held list's size, its bytes, and why `b` waits (false when it does not).
size_t HeldCount();
size_t HeldBytes();
bool HeldWhy(BoardKey b, Why& out);

}  // namespace join

// ---- content_send ----
namespace send {

// This peer's armed writes, and the stream of a picture to a peer.
void Tick(uint64_t nowMs);
B::Handle SendTo(int slot, BoardKey b, uint32_t rev, B::BytesPtr bytes,
                 std::function<void(B::Handle, const B::SendStatus&)> onEnd);
void Clear();

}  // namespace send

// ---- content_sink ----
namespace sink {

// The Picture type registered with the bulk transfer.
bool Register();
// Strikes found off the game thread are queued; the game thread counts them and ends a client at the third.
void DrainStrikes();
void FlushTally(uint64_t nowMs);
// The facts a stream is admitted against: the object's own when this peer has published it. A CLIENT's copy of the host's
// picture of an object it has not published yet is admitted all the same, under the hard ceiling and with no size (0 x 0): the
// copy is held until the object is there. False: the host has no such object, which refuses the stream.
bool AdmitFacts(bool host, const Adapter& a, Key key, ObjectFacts& out);
// What a client has earned, kept per PERSON for the host session (the proved guid; a peer with none is kept by its occupancy's
// life), so a reconnect does not reset the count: the strikes counted, and the decode failures of a walk that passed.
struct StrikeCounts {
    uint8_t strikes = 0;
    uint8_t decodeFails = 0;
};
StrikeCounts& StrikeCountsKeyed(const std::string& guid, int slot);
// The session ended: the counts of every person go.
void ForgetStrikeCounts();
// Applies `c` to its object now. Done: applied. Refused: not applied, and not to be (the answer to the author is owed).
// Wait*: it cannot yet, and says why (WaitAnnounce: a host's copy whose revision the host has not announced here).
enum class Applied : uint8_t { Done, Refused, WaitNoObject, WaitCanvas, WaitAnnounce };
Applied ApplyCopy(const Copy& c);

}  // namespace sink

}  // namespace coop::object_content::detail
