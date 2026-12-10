// coop/interactables/device_occupancy_internal.h -- what the four units of the device occupancy lane share:
// the local lifecycle (device_occupancy.cpp), the claim table (claim_table.cpp), the desk FSM-hold
// (desk_fsm_hold.cpp) and the deny gate (claim_deny_gate.cpp).
// Impl-private: nothing outside coop/interactables includes this. Game thread.

#pragma once

#include "coop/interactables/device_occupancy.h"
#include "coop/net/protocol.h"

#include <cstdint>
#include <string>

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

// Why the local player leaves a device by force: another slot holds it, or the verdict refuses it.
enum class LoseWhy : uint8_t { Race, EndedByHost, Refused };
// The local claim `key` is lost (a verdict, not this peer's choice): its record ends, its lanes are told Lost, and
// the interface driver takes the deny exit with `why`'s chat line. `holder` names the slot that holds the device
// (0xFF: none); `reason` is the host's op 3/4 reason byte, handed to the lanes' EndFns (0: none). No record for `key`:
// nothing happens.
void Lose(const std::wstring& key, LoseWhy why, uint8_t holder, uint8_t reason = 0);
// CLIENT: a free of a key whose class has a revision provider reached this peer (the host's op 0 or op 3, or its
// announce): the registered FreeRevFns are told. Not called for a class with no provider.
void NoteFreeRev(const std::wstring& key, uint32_t rev, uint8_t endingSlot);
// HOST: the verdict `op` (claim_op::kEnded or kRefused) was queued to `slot` for `key`: the lane registered for the key's
// prefix (RegisterHostVerdict) is told, after the queueing. No lane for the prefix: nothing happens.
void NoteHostVerdict(const std::wstring& key, uint8_t slot, uint8_t op, uint8_t reason);
// The host asked this peer to end the claim `key`: the interface is closed without a click or a ClaimEnded (a
// notebook's open text is committed first), the lanes are told Requested, and the interface's own falling edge
// Drops it. No record for `key`: nothing happens.
void EndLocal(const std::wstring& key);
// The host's verdicts as this peer's record of `key` hears them: the generation the host granted it (a claim sent
// before its verdict has none), whether the record is of that generation, and a refusal (op 4), which ends a claim
// the host has not granted.
void NoteGrant(const std::wstring& key, uint8_t gen);
bool GenIs(const std::wstring& key, uint8_t gen);
void Refused(const std::wstring& key, uint8_t reason);

// The claim table (claim_table.cpp): the host's arbitration table and the client's mirror of it.
namespace claim_table {
enum class GrantCause : uint8_t { Claim, FsmHold };
enum class EndWhy : uint8_t { Release, Leaver, WorldDown, FsmEnd, Bound, KnockedDown };
struct GrantResult {
    bool granted = false;
    uint8_t holder = 0xFF;   // the other slot that holds the key when not granted
    uint8_t holderGen = 0;   // the generation of its grant
    uint8_t refusal = 0;     // claim_refusal::k* when the host refused the claim (no holder then)
};
// HOST: write the row of `key` for `slot` (a re-grant to the holder keeps the row) and, connected, broadcast it. A
// new row is held to the key's class (claim_classes): refused for a key of no class, within the cooldown after the
// host asked this peer to end its claim of it, past the class's cap, past the peer's 16 rows.
GrantResult Grant(coop::net::Session* s, const std::wstring& key, uint8_t slot, GrantCause cause);
// HOST: erase the row of `key` and, connected, broadcast the release (the bound's end: the ended verdict, op 3). The
// free carries the revision of the key's class provider. A cooldown marker for the class follows an end the host asked
// for: the bound's end, and the holder's release after the end request. False: no row.
bool End(coop::net::Session* s, const std::wstring& key, EndWhy why);
// HOST: end every physical claim (not an FSM-hold) `slot` holds, for its fall (a ragdoll or a death): the ended verdict
// goes out and, for the host's own slot, the local record and lanes take it too.
void EndKnockedDown(coop::net::Session* s, uint8_t slot);
// HOST: ask the holder of `key` to end its claim (op 2 for the row's generation); the host's own claim ends on the spot.
void RequestEnd(coop::net::Session* s, const std::wstring& key);
// HOST, each tick: ask the holder of a row older than its class's age cap to end it; end a client's row whose end
// request has stood past the class's bound.
void HostTick(coop::net::Session* s);
// The change `what` of the table to the drill's observer (device_occupancy.h, dev::SetObserver); a call with none set is
// a pointer test.
void Note(dev::Seen what, const std::wstring& key, uint8_t slot, uint8_t gen, uint8_t reason);
// HOST: the first time it is asked for the cooldown marker of (key, slot) it answers true, then false.
bool TakeCooldownNotice(coop::net::Session* s, const std::wstring& key, uint8_t slot);
// HOST: a slot's budgets and markers start afresh (it left).
void ForgetSlot(uint8_t slot);
// The words of a refusal reason (claim_refusal::k*).
const char* RefusalName(uint8_t reason);
// HOST: the generation of the row's last grant; 0 when the key was never granted.
uint8_t GenOf(const std::wstring& key);
// The holder of `key` in this peer's table, 0xFF when free.
uint8_t Holder(const std::wstring& key);
bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder);
// CLIENT: the host's verdict names `slot` the holder of `key` (with the grant's `gen`), or frees it.
void MirrorSet(const std::wstring& key, uint8_t slot, uint8_t gen);
void MirrorFree(const std::wstring& key, uint8_t slot);
// `rev`: the revision a free of a class with a provider carries (HOST, ops 0 and 3); zero otherwise.
void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, uint8_t op, uint8_t gen, uint32_t rev = 0);
// HOST: one op 0 to `toSlot` with the slot kAnnounceNoHolder and `rev` (AnnounceRev); whether the send took it.
bool SendAnnounce(coop::net::Session* s, int toSlot, const std::wstring& key, uint32_t rev);
// Close the window of the refusals of what a client sent that no client may send (call it from the tick).
void FlushTally();
void Clear();
}  // namespace claim_table

// CLIENT, each tick: the rows a developer's mirror gate holds that it now lets through are applied (claim_table.cpp).
void TickHeldRows();

// The claim classes of the enterable devices (device_classes.cpp), registered from Install.
namespace device_classes {
void Register();
}  // namespace device_classes

// The desk FSM-hold and the dead clients (desk_fsm_hold.cpp).
namespace desk_fsm_hold {
void ReconcileDeskFsmHold(coop::net::Session* s);
bool Active();
void Clear();
void ForgetSlot(int slot);   // a slot left: it no longer lies dead
void ForgetAllDead();
void ResetOnDisconnect();
void InstallListeners();
// HOST's own fall (a ragdoll or a death), raised by the local half of the tick: its claims end at the next reconcile.
void NoteLocalFell();
}  // namespace desk_fsm_hold

// The use-input deny gate, its aim memo and the busy line (claim_deny_gate.cpp).
namespace claim_deny_gate {
void InstallObservers();
// The chat line of a deny: another peer holds the device (Race), the host ended this peer's use (EndedByHost), or
// the host refused the claim (Refused). The device's name is the aim memo's when it is fresh, else the key's.
void PushLoseLine(LoseWhy why, const std::wstring& key, const std::wstring& deviceName, uint8_t holder);
const std::wstring& MemoName();
const std::wstring& MemoKey();
uint64_t MemoLastTick();
void ResetOnDisconnect();
}  // namespace claim_deny_gate

}  // namespace coop::device_occupancy
