// coop/world/light_string_internal.h -- the parts of the string-of-lights lane, from the bottom up: the blob's grammar
// (light_string_wire.cpp), what the halves share (light_string_state.cpp), the host's judge of a guest's lay
// (light_string_judge.cpp), the host's half (light_string_host.cpp) and the guest's (light_string_client.cpp). On top stands
// the lane itself, which watches the game (light_string_sync.cpp): no part below uses it. Not for any other file.

#pragma once

#include "coop/element/death_seam.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session_config.h"  // Role
#include "coop/session/disconnect_edge.h"
#include "coop/world/light_string_rules.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::light_string_sync::detail {

using ue_wrap::FVector;

// A blob is an op, a key, then what the op says. LightString: a string that stands; one that is gone, with the player whose
// ask ended it; the two ends of a joiner's set (no key); a take the host refused; one the set names by its key alone, its
// points past the wire. LightStringAsk: a string hung, one to take down.
enum Op : uint8_t { kHave = 1, kGone = 2, kSetBegin = 3, kSetEnd = 4, kRefused = 5, kLay = 6, kTake = 7, kKeep = 8 };
inline constexpr uint8_t kNoTaker = 0xFF;

inline constexpr size_t kMaxKey = 128;
// Three floats a point, in one blob less the headroom its op, key and count fit in.
inline constexpr size_t kMaxWirePoints = (coop::blob_chunks::MaxBlobBytes() - 2048) / (3 * sizeof(float));
inline constexpr int kSendsPerTick = 8;

// The item's two classes: lit, and with no light (a subclass of the lit one).
inline constexpr const wchar_t* kLitClass = L"prop_xmaslights_C";
inline constexpr const wchar_t* kNoLightClass = L"prop_xmaslights_nolight_C";

struct String {
    std::wstring key;
    bool noLight = false;
    std::vector<FVector> points;
};

// ---- the wire's grammar (light_string_wire.cpp) ----------------------------------------------------------------------

bool KeyOk(const std::wstring& key);
std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key);
std::vector<uint8_t> Blob(uint8_t op, const String& s);
std::vector<uint8_t> GoneBlob(const std::wstring& key, uint8_t taker);

// The rest of a string after its key, from `o` to the blob's end. TooMany: more points than `most`, none of them read.
enum class Body : uint8_t { Ok, TooMany, Bad };
Body ReadString(const std::vector<uint8_t>& b, size_t& o, size_t most, String& s);

// ---- what the halves share (light_string_state.cpp) -------------------------------------------------------------------

extern Counters g_counters;
extern std::vector<ue_wrap::CachedObjRef> g_finished;   // strings a player finished, read at the lane's next tick
extern int g_building;                            // the lane's own finish is running
void SetSession(coop::net::Session* session);
coop::net::Session* Bound();                      // the session last set, running or not
coop::net::Session* Live(coop::net::Role role);   // the running session of that role, or null
uint32_t NextSeq();
void ListNow(std::vector<void*>& out);            // every string of this world, one built earlier in this frame too
void* Find(const std::wstring& key);              // the finished string of that key: a walk of the class
bool Read(void* string, String& out);             // a finished string the wire carries; `out.key` is set either way
bool Same(void* string, const String& s);
void* Build(const String& s);                     // the lane's own finish, which is no player's
bool IsQueuedFinish(const void* string);          // a player's finish not yet told
void SetWireBound(size_t points);                 // [dev] see dev::SetWireBound

// ---- the host's judge (light_string_judge.cpp) -----------------------------------------------------------------------

// Whether `slot`'s body is within `reachCm` of the nearest of these points.
bool InReach(coop::net::Session& s, int slot, const std::vector<FVector>& points, float reachCm);

// A guest's lay of 2 to kMaxGuestPoints points, after its budget: the first rule it fails, or kCount. `maker` is the
// sender's guid, `standing` the strings of that player's that stand. Spends the sender's hold.
Refusal JudgeLay(coop::net::Session& s, int slot, const String& in, const std::string& maker, size_t standing);

// ---- the host's half (light_string_host.cpp) -------------------------------------------------------------------------

namespace host {
void Tick(coop::net::Session& s);
void FlushLog();
void OnAsk(coop::net::Session& s, int slot, const std::vector<uint8_t>& blob);
void Broadcast(coop::net::Session& s, const std::vector<uint8_t>& blob);   // to every guest whose world is ready
void QueueJoin(int slot);
void OnPeerLeft(int slot);
void OnEnd(const coop::element::death_seam::ActorEnd& end);
uint64_t KeyNote(void* string);
uint32_t Owed();
bool Idle();                                   // no outbox holds a word
void ResetBudgets(int slot);                   // [dev] the four below: coop::light_string_sync::dev's
void PresetShare(int slot, size_t strings);
size_t ShareOf(int slot);
void SayGrantTwice(bool on);
void Reset(coop::subsystems::DisconnectEdge edge);
}  // namespace host

// ---- the guest's half (light_string_client.cpp) ----------------------------------------------------------------------

namespace client {
void Tick(coop::net::Session& s);
void OnWord(const std::vector<uint8_t>& blob);   // the host's, assembled
void Hung(const String& mine);                   // a string this player finished, asked of the host
ue_wrap::script_gate::Verdict OnActionPre(const ue_wrap::script_gate::Call& c);
bool Idle();                                     // no word of the host's or ask of this player's waits
void HoldWords(bool on);                         // [dev] see coop::light_string_sync::dev
void HoldAsks(bool on);                          // [dev] the same
size_t AsksWaiting();                            // [dev] the same
void Reset();
}  // namespace client

}  // namespace coop::light_string_sync::detail
