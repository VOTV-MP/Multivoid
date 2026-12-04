// coop/interactables/device_occupancy_internal.h -- what the four units of the device occupancy lane share:
// the local lifecycle (device_occupancy.cpp), the claim table (claim_table.cpp), the desk FSM-hold
// (desk_fsm_hold.cpp) and the deny gate (claim_deny_gate.cpp).
// Impl-private: nothing outside coop/interactables includes this. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::device_occupancy {

// The signal desk's claim key: the desk FSM-hold's row, the host's physical grant that supersedes it, and the one
// device whose press opens the screen only at one button.
inline constexpr const wchar_t* kDeskClaim = L"desk";

// Owned by the local lifecycle (device_occupancy.cpp).
// The session Install stored, or null before it.
coop::net::Session* ActiveSession();
uint8_t LocalSlot();
// The SAT console drill's red arm: every console claims the one key "sat" (a developer knob, off).
std::wstring ConsoleKey(std::wstring key);
// The client's verdict named another slot: when this peer holds `key` it is the loser of the race and leaves the device.
void LostRace(const coop::net::DeviceClaimPayload& p, const std::wstring& key, uint8_t mySlot);

// The busy table: claim key to holding peer slot (claim_table.cpp). The host's arbitration table, the client's mirror.
namespace claim_table {
std::mutex& Mutex();
std::unordered_map<std::wstring, uint8_t>& Busy();
bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder);
void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, bool busy);
void Clear();
}  // namespace claim_table

// The desk FSM-hold and the dead clients (desk_fsm_hold.cpp).
namespace desk_fsm_hold {
void ReconcileDeskFsmHold(coop::net::Session* s);
bool Active();
void Clear();
void ForgetSlot(int slot);   // a slot left: it no longer lies dead
void ForgetAllDead();
void ResetOnDisconnect();
void InstallLifeListener();
}  // namespace desk_fsm_hold

// The use-input deny gate, its aim memo and the busy line (claim_deny_gate.cpp).
namespace claim_deny_gate {
void InstallObservers();
void PushBusyLine(const std::wstring& key, const std::wstring& deviceName, uint8_t holder);
const std::wstring& MemoName();
const std::wstring& MemoKey();
uint64_t MemoLastTick();
void ResetOnDisconnect();
}  // namespace claim_deny_gate

}  // namespace coop::device_occupancy
