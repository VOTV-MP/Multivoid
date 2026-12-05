// coop/props/wire_sync_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire lane's files share.
// wire_sync.cpp holds the watches, the client's asks and the host's words; wire_sync_judge.cpp the host's judge of a
// client's asks; wire_sync_ends.cpp a wire's keys and ends and this peer's copy of a wire; wire_sync_power.cpp the parts
// a circuit shows. Game thread only.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::wire_sync::detail {

namespace N = coop::net;
namespace R = ue_wrap::reflection;

extern N::Session* g_session;
extern bool g_applying;   // a wire, pass, part, cut or flip this lane runs
extern Counts g_counts;

bool IsHost();
bool IsClient();

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

constexpr const wchar_t* kSwitchClass = L"prop_wireComponent_switch_C";
constexpr const wchar_t* kButtonClass = L"prop_wireComponent_button_C";
constexpr const wchar_t* kSparkClass = L"prop_wireSpark_C";
constexpr uint8_t kSwitchAction = 5;   // the switch's action menu number: it flips `active`
constexpr uint8_t kButtonAction = 4;   // the button's: it passes its wire on its next tick

bool IsWire(void* o);
bool IsPart(void* o);
// `o`'s class is `cls` or descends from it (the teleport orb is a teleport beam).
bool IsA(void* o, const wchar_t* cls);
uint32_t EidOf(void* a);

// The [dev] reds of the wire drill (coop/config/config_registry_rows_dev_wire.inc), each read once.
bool DrawAskOff();
bool CutAskOff();
bool SparkAskOff();
bool ButtonAskOff();
bool SwitchAskOff();
bool SwitchStateOff();
bool PowerOff();
bool JoinOff();
bool JudgeOff();
bool PartsReplayOff();
bool TpOrderOff();

// ---- wire_sync_ends.cpp ----

std::string KeyOf(void* wire);
void SetKey(void* wire, const char* key);
std::string AssignKey(void* wire);
void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k);
// A key off the wire, ended within its array.
std::string KeyText(const char (&src)[N::kWireKeyChars]);
// This peer's wire under `key`, null for none. A miss walks the wires once to find it (a message's, never a tick's).
void* FindWire(const std::string& key);
void NoteWire(const std::string& key, void* wire);
void ForgetWires();
void Destroy(void* a);
// The end a hit names: false for an actor no peer can name (the level's own geometry, a creature).
bool EndOfHit(void* actor, void* component, const ue_wrap::FVector& at, N::WireEnd& e);
// The end's own fields in range: its kind, its wire end, its place finite.
bool EndValid(const N::WireEnd& e);
// The actor an end names on this peer, null when it is not here.
void* EndActor(const N::WireEnd& e);
// The actor, component and place an end names on this peer.
bool Resolve(const N::WireEnd& e, void*& actor, void*& comp, ue_wrap::FVector& at);
// This peer's copy of a wire between two ends, made as the wire tool makes one; null when an end is not here or the
// wire's own attach took it down.
void* MakeWire(const N::WireEnd& a, const N::WireEnd& b);

// ---- wire_sync.cpp: the host's words ----

// HOST: a wire its world made, given its key and sent to every peer (`asker` 0xFF for the host's own).
void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b, uint8_t asker, uint16_t nonce);
// HOST: the wire under `key` is gone: to every peer (`slot` -1) or one.
void HostCut(const std::string& key, int slot);
// HOST: a switch's `active`, to every peer (`slot` -1) or one. False when it does not read or was not sent.
bool SendSwitch(void* sw, int slot);
// Runs a part's own wirePass, as the circuit would.
void RunPart(void* part);
// Runs a wire's own pass.
void RunPass(void* wire);
// The wire, or part, a spark's pulse names; null for none here.
void* PulseTarget(const N::WirePulsePayload& p);

// ---- wire_sync_judge.cpp ----

// HOST: a client's ask, its fields checked, queued behind the sender's others.
void QueueAsk(uint8_t slot, const N::WireAskPayload& p);
void QueueCut(uint8_t slot, const N::WireCutPayload& p);
void QueuePulse(uint8_t slot, const N::WirePulsePayload& p);
// HOST: a refusal at the door, before any queue (a field out of range).
void RefuseAtDoor(uint8_t slot, Why why);
// HOST: each sender's queue head served, and each held spark run. Once a frame.
void JudgeTick();
// HOST: the asks waiting in every sender's queues.
uint32_t Queued();

// ---- wire_sync_power.cpp ----

// HOST: a part's wirePass ended: it is lit while it is passed.
void NotePassed(void* part);
// HOST: the parts' edges sent; CLIENT: the parts the host says are on shown. Once a frame.
void PowerTick(uint64_t frame);
// HOST: the parts on, to a joiner.
void SendPowerTo(int slot);
void OnPowerMsg(const N::WirePowerPayload& p);
bool PowerShown(uint32_t eid);
// CLIENT: a part bound after its word came shows its flame.
void PowerOnBound(uint32_t eid, void* actor);
void PowerReset();

}  // namespace coop::wire_sync::detail
