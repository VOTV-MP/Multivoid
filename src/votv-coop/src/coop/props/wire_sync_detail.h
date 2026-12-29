// coop/props/wire_sync_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire lane's files share.
// wire_sync.cpp holds the watches, the client's asks and the host's words; wire_sync_judge.cpp the host's judge of a
// client's asks; wire_sync_ends.cpp a wire's ends and this peer's copy of a wire. Game thread only.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::wire_sync::detail {

namespace N = coop::net;
namespace R = ue_wrap::reflection;

inline constexpr const wchar_t* kWireClass = L"wire_C";

extern N::Session* g_session;
extern bool g_applying;  // a wire this lane makes or destroys
extern Counts g_counts;

bool IsHost();
bool IsClient();

// The [dev] red arm of the wire drill (wire_red), read once.
bool Red(const char* arm);

// ---- wire_sync_ends.cpp ----

// `o`, which the engine has just handed the caller, is a live wire.
bool IsWire(void* o);
// An object property of a live wire, null when it does not read.
void* PartOf(void* wire, R::InstanceOffset& prop);
void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k);
// A key off the wire, ended within its array.
std::string KeyText(const char (&src)[N::kWireKeyChars]);
// This peer's wire under `key`, null for none. A miss walks the wires once to find it (a message's, never a tick's).
void* FindWire(const std::string& key);
void NoteWire(const std::string& key, void* wire);
void ForgetWires();
void Destroy(void* wire);
// The end a hit names: false for an actor no peer can name (the level's own geometry, a creature).
bool EndOfHit(void* actor, void* component, const ue_wrap::FVector& at, N::WireEnd& e);
// The end's own fields in range: its kind, its wire end, its place finite and near.
bool EndValid(const N::WireEnd& e);
// The actor an end names on this peer, null when it is not here.
void* EndActor(const N::WireEnd& e);
// Whether `wire` runs between the actors the two ends name.
bool RunsBetween(void* wire, const N::WireEnd& a, const N::WireEnd& b);
// This peer's copy of a wire between two ends, made as the wire tool makes one; null when an end is not here or the
// wire's own attach took it down.
void* MakeWire(const N::WireEnd& a, const N::WireEnd& b);

// ---- wire_sync.cpp: the host's words ----

// The owner of a world: a wire its world made, given its key, kept for a joiner and sent to every peer.
void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b);
// HOST: the wire under `key` is gone: to every peer (`slot` -1) or one.
void HostCut(const std::string& key, int slot);

// ---- wire_sync_judge.cpp ----

// HOST: a client's ask, its fields checked, queued behind the sender's others.
void QueueAsk(uint8_t slot, const N::WireAskPayload& p);
void QueueCut(uint8_t slot, const N::WireCutPayload& p);
// HOST: a refusal at the door, before any queue (a field out of range).
void RefuseAtDoor(uint8_t slot, Why why);
// HOST: each sender's queue head served. Once a frame.
void JudgeTick();

}  // namespace coop::wire_sync::detail
