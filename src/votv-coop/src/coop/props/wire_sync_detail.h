// coop/props/wire_sync_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire lane's files share.
// wire_sync.cpp holds the watches, the client's asks and what the wire messages do; wire_sync_judge.cpp the host's judge of
// a client's asks; wire_sync_ends.cpp a wire's ends, this peer's copy of a wire and the book of the wires and cuts. The state
// all three read is defined here, so that none of them uses another for it. Game thread only.

#pragma once

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // rows::wire_red
#include "coop/config/list_knob.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/wire_sync_types.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::wire_sync::detail {

namespace N = coop::net;
namespace R = ue_wrap::reflection;

inline constexpr const wchar_t* kWireClass = L"wire_C";

inline N::Session* g_session = nullptr;
inline bool g_applying = false;  // a wire this lane makes or destroys
inline Counts g_counts;

inline bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
inline bool IsClient() {
    return g_session && g_session->running() && g_session->role() == N::Role::Client && g_session->connected();
}

// The [dev] red arm of the wire drill (wire_red), read once.
inline bool Red(const char* arm) {
    static const std::string s_arms = coop::config::ResolveString(coop::config_registry::rows::wire_red);
    return coop::config::ListHas(s_arms, arm);
}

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
// The session's end: the wires found and the keys cut.
void ForgetWires();
// The world's change: the rows of the drawn wires too, which name the old world's elements.
void ForgetBook();
void Destroy(void* wire);
// The end a hit names: false for an actor no peer can name (the level's own geometry, a creature).
bool EndOfHit(void* actor, void* component, const ue_wrap::FVector& at, N::WireEnd& e);
// The end's own fields in range: its kind, its wire end, its place finite and near.
bool EndValid(const N::WireEnd& e);
// The actor an end names on this peer, null when it is not here. A wire is here only with both its own actors.
void* EndActor(const N::WireEnd& e);
// Whether `wire` runs between the actors the two ends name.
bool RunsBetween(void* wire, const N::WireEnd& a, const N::WireEnd& b);
// This peer's copy of a wire between two ends, made as the wire tool makes one; null when an end is not here or the
// wire's own attach took it down.
void* MakeWire(const N::WireEnd& a, const N::WireEnd& b);

// The owner of a world: a wire its world made, given its key, kept for a joiner and sent to every peer.
void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b);
// HOST: the wire under `key` is gone: to every peer (`slot` -1) or one.
void HostCut(const std::string& key, int slot);
// A key cut this session.
void NoteCut(const std::string& key);
bool WasCut(const std::string& key);
// HOST: the keys cut and the wires that stand, to the joiner in `slot`.
void TellJoiner(int slot);

// ---- wire_sync_judge.cpp ----

// HOST: a client's ask, its fields checked, queued behind the sender's others.
void QueueAsk(uint8_t slot, const N::WireAskPayload& p);
void QueueCut(uint8_t slot, const N::WireCutPayload& p);
// HOST: a refusal at the door, before any queue (a field out of range).
void RefuseAtDoor(uint8_t slot, Why why);
// HOST: each sender's queue head served. Once a frame.
void JudgeTick();

}  // namespace coop::wire_sync::detail
