// coop/props/wire_sync_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire lane's files share.
// wire_sync.cpp holds the watches, the drawing, the circuit's gates and the message entries; wire_sync_ends.cpp a wire's
// keys and ends and this peer's copy of a wire; wire_sync_power.cpp the parts a circuit shows. Game thread only.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::wire_sync::detail {

namespace N = coop::net;
namespace R = ue_wrap::reflection;

extern N::Session* g_session;
extern bool g_applying;   // a wire, pass, part or cut this lane runs
extern uint32_t g_made, g_cuts, g_pulses, g_partsOn, g_refused;

bool IsHost();
bool IsClient();

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

bool IsWire(void* o);
bool IsPart(void* o);
uint32_t EidOf(void* a);

// ---- wire_sync_ends.cpp ----

std::string KeyOf(void* wire);
void SetKey(void* wire, const char* key);
std::string AssignKey(void* wire);
void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k);
// A key off the wire, ended within its array.
std::string KeyText(const char (&src)[N::kWireKeyChars]);
// This peer's wire under `key`, null for none. A miss walks the wires once to find it.
void* FindWire(const std::string& key);
void NoteWire(const std::string& key, void* wire);
void ForgetWires();
void Destroy(void* a);
// The end a hit names: false for an actor no peer can name (the level's own geometry, a creature).
bool EndOfHit(void* actor, void* component, const ue_wrap::FVector& at, N::WireEnd& e);
// The actor, component and place an end names on this peer.
bool Resolve(const N::WireEnd& e, void*& actor, void*& comp, ue_wrap::FVector& at);
// This peer's copy of a wire between two ends, made as the wire tool makes one; null when an end is not here or the
// wire's own attach took it down.
void* MakeWire(const N::WireEnd& a, const N::WireEnd& b);

// ---- wire_sync_power.cpp ----

// HOST: a part's wirePass ended: it is lit while it is passed.
void NotePassed(void* part);
// HOST: the parts' edges sent; CLIENT: the parts the host says are on shown. Once a frame.
void PowerTick(uint64_t frame);
// HOST: the parts on, to a joiner.
void SendPowerTo(int slot);
void OnPowerMsg(const N::WirePowerPayload& p);
void PowerReset();

}  // namespace coop::wire_sync::detail
