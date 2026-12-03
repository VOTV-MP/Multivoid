// coop/world/ground_hose_internal.h -- the garden hose lane's parts and what they share: the wire's grammar
// (ground_hose_wire.cpp), the host's judge of a client's route (ground_hose_judge.cpp), the host's half (ground_hose_host.cpp), the
// client's half (ground_hose_client.cpp) and the lane's core, which watches the game (ground_hose_sync.cpp). Not for any other file.
// Adapted from Watchers of the Void (ElvardFIC/WatchersOfTheVoid, MIT); see THIRD-PARTY-NOTICES.md.

#pragma once

#include "coop/world/ground_hose_sync.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
}

namespace coop::ground_hose_sync::detail {

using Clock = std::chrono::steady_clock;
using SaveRecord = ue_wrap::save_record::SaveRecord;
using coop::ground_hose_sync::Counters;

// The blob's op byte: GroundHoseState carries a record (state), a gone, or the host's answer to a refused route (answer: a
// record the client lays whatever it sent since); GroundHoseIntent a client's route (state) or its removal (gone). An
// answer to a refusal of a key the host holds no hose under is a gone, which a client applies at once as it applies any.
inline constexpr uint8_t kOpState = 1;
inline constexpr uint8_t kOpGone = 2;
inline constexpr uint8_t kOpAnswer = 3;

// A send the lane refused is tried again this often, the refused ones only.
inline constexpr auto kRetryEvery = std::chrono::seconds(1);

// ---- the wire's grammar (ground_hose_wire.cpp) ----------------------------------------------------------------------

// A hose's key as the wire may carry it.
bool ValidKey(const std::wstring& key);

// A hose's record as the wire may carry it: the class is the hose's, the two keys are there, every point is in the world and
// there are not too many (the blob bound, less the record's own header).
bool RecordSane(const SaveRecord& r);
size_t MaxPoints();

// What a hose is, for "has it changed" and "is this the host's answer to my route": its key, its points and its two keys.
uint64_t Print(const SaveRecord& r);

std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key, const SaveRecord* rec);

// The op and key a blob opens with, read before the record is: a refusal of what follows can name its key.
bool PeekKey(const std::vector<uint8_t>& blob, uint8_t& op, std::wstring& key);

// The whole blob: the op, the key and, for a state or an answer, a sane record under that key. An answer is the host's word:
// `fromHost` false (a client's intent) refuses it.
bool Parse(const std::vector<uint8_t>& blob, uint8_t& op, std::wstring& key, SaveRecord& rec, bool fromHost);

// A record this peer read from a hose and the wire can carry: sane, and its blob under the transport's bound. One that is
// not is said once, with its key and size, and remembered by its print, so the next event on the same record is silent.
bool Sendable(const SaveRecord& rec, const std::vector<uint8_t>& blob, const std::wstring& key, uint64_t print);

// The live hose whose key is `key`, or null.
void* HoseByKey(const std::wstring& key);

// Forget the records refused as unsendable (a world's end).
void ForgetUnsendable();

// ---- the host's judge (ground_hose_judge.cpp) -----------------------------------------------------------------------

// A client's route, judged: the record the host lays, built from the checked fields alone, and the two ends it ties.
struct Route {
    SaveRecord rec;
    void* faucet = nullptr;
    void* sprinkler = nullptr;
};

// Whether the host lays the route `wire` (a client's record of the hose under `key`) from a sender standing at `by`.
// `existing` is the host's hose under that key, or null for a new one. True fills `out`; false names why. The sender's word is
// the points and the two keys, and nothing else of the record.
bool JudgeRoute(const SaveRecord& wire, const std::wstring& key, void* existing, const ue_wrap::FVector& by, Route& out,
                Refusal& why);

// Whether a sender standing at `by` is within reach of a hose as `hoseRec` records it (its nearest point): the reach of a
// removal, and of a re-lay of a hose the host holds.
bool InTakeReach(const ue_wrap::FVector& by, const SaveRecord& hoseRec);

// ---- the core (ground_hose_sync.cpp) --------------------------------------------------------------------------------

extern Counters g_counters;
coop::net::Session* Live();
uint32_t NextSeq();

enum class Sent : uint8_t { Ok, Failed, Withheld };
enum class Verdict : uint8_t { Done, Retry };

// The lane's own apply is running: the game's finish and detachSprinkler inside it are not a player's.
extern int g_applying;
class Applying {
public:
    Applying() { ++g_applying; }
    ~Applying() { --g_applying; }
    Applying(const Applying&) = delete;
    Applying& operator=(const Applying&) = delete;
};

// The hoses an event named, read at the next drain and not inside the call that named them, so a function that writes
// more after its finish (connectHose's sprinkler) has written it. `force` sends although the print is the one told.
struct Dirty {
    ue_wrap::CachedObjRef ref;
    bool force = false;
    Clock::time_point due{};
};
extern std::vector<Dirty> g_dirty;

// A hose's end of play, from the engine's sink, which reads nothing of the actor.
struct Death {
    void* hose = nullptr;
    std::wstring key;
    Clock::time_point due{};
};
extern std::vector<Death> g_deaths;

// A hose a player changed, to be read at the next drain.
void Note(void* hose, bool force);

// A hose this peer has told the other side of: its end of play is then a word to send.
void Track(void* hose, const std::wstring& key);
// A hose the lane itself is about to destroy at the other side's word: its end of play is not this peer's news.
void ForgetTracked(void* hose);

// ---- the host's half (ground_hose_host.cpp) -------------------------------------------------------------------------

namespace host {
void Tick(coop::net::Session& s, Clock::time_point now);
// A client's blob, assembled: its budget spent, then queued for the next tick.
void OnIntent(coop::net::Session& s, int slot, const std::vector<uint8_t>& blob);
// The host's hoses, and a gone for each the joiner's save holds that none does now, owed to the joiner alone.
void QueueJoin(int slot);
// The keys of the hoses standing when slot's save was cut, kept for its QueueJoin; and their drop.
void CaptureCut(int slot);
void ClearCut(int slot);
void OnPeerLeft(int slot);
void Reset();
void Summary();
}  // namespace host

// ---- the client's half (ground_hose_client.cpp) ---------------------------------------------------------------------

namespace client {
void Tick(coop::net::Session& s, Clock::time_point now);
// The host's blob, assembled: kept until it can be laid.
void OnState(const std::vector<uint8_t>& blob);
// A route sent as a forged client's (DevSendIntent): counted as any intent. True when the transport took it.
bool DevSend(coop::net::Session& s, const SaveRecord& rec);
void Reset();
void Summary();
}  // namespace client

}  // namespace coop::ground_hose_sync::detail
