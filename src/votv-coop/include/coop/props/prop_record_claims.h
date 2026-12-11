// coop/props/prop_record_claims.h -- what a lane owns of a prop's save record (coop/props/prop_save_data).
//
// A lane that already carries a prop's state declares what it owns, from its own Install, and the record lane then
// stays out of it. Two lanes writing one field is the parallel path RULE 2 forbids, and the owning lane is the one that
// can hold the field properly: it has the compare-and-swap, the conflict window and the per-verb dirty mark that a
// record cannot have. Declared at the owner, so a lane that gains a field says so where it lives. Two sizes of claim:
//   - the WHOLE CLASS: the record lane neither captures nor applies it;
//   - FIELDS of a class's record: the record lane carries the class, and a KeepScope says who keeps their own values:
//       HostOnly: the record carries the field to the clients, and the host keeps its own value against a client's
//                 record intent (prop_save_data's keep);
//       EveryPeer: another lane carries the field (a state kind), and no record writes it anywhere but at its owner: the
//                 host keeps its value against a client's intent, and a client keeps its own against the host's record.
//                 A record that BIRTHS a new client actor keeps the class default there (the keep captures the newborn's own
//                 getData), so the declaring lane delivers the field itself at every birth and at a join.
// One table, one resolved answer per UClass (a claim covers the class and its descendants). Game thread.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace coop::prop_record_claims {

// The whole class is the lane's. Idempotent: every caller declares from its Install, which is a retry pump re-entered
// every tick, and only a NEW claim clears the resolved answers.
void DeclareClassOwnedElsewhere(const wchar_t* className);

// Who keeps their own value of a declared field against a record that names it.
enum class KeepScope : uint8_t { HostOnly, EveryPeer };

// A claim's judge of every record a CLIENT authors that reaches a host actor past the keep: the awaited birth (a dropped held
// piece births a new prop from the record the host awaits, which the keep exempts by default) AND the hand record (the host
// writes a client's hand record into that hand's display mirror, hand_record_sync). Its rules:
//   1. It runs on the HOST only, and only for such a record's claimed fields.
//   2. It is a JUDGE: it answers accept or refuse and never mutates the record or the actor.
//   3. A refusal gets the outcome a kept field gets: the claimed fields stay in the keep, so the actor keeps its own value (a
//      newborn its class default) and the lane's own state delivers the value. It is counted and said once per class
//      (NoteClientRecordRefused), never dropped silently.
//   4. A null accept is exactly today's path for every other claimant: one null check.
//   5. It gets the record's sender slot and the actor, and judges the record's value at the claimed field.
// With several claimants on one class a refusal keeps the fields of all of them: the keep is the class's, not the claim's.
using AcceptFn = bool (*)(void* actor, uint8_t senderSlot, const ue_wrap::save_record::SaveRecord& rec);

// These fields of the class's record are the lane's. Idempotent the same way; fields declared in separate calls add up. A
// declaration with a field no record can address (a group past the record's ten, an empty count) is refused whole, with one
// error line naming the class and the field, and holds nothing. An EveryPeer declaration is a promise: the record never carries
// the field to a client actor born from it, so the declaring lane delivers the field at every birth and at a join. `accept` is
// optional, one per class (a later non-null one replaces an earlier).
void DeclareFieldsOwnedElsewhere(const wchar_t* className, std::initializer_list<ue_wrap::save_record::RecordField> fields,
                                 KeepScope scope = KeepScope::HostOnly, AcceptFn accept = nullptr);

// The client-record judge of `actor`'s class, null when no claim of the class (or of a class it descends from) set one.
AcceptFn ClientRecordAcceptFor(void* actor);
// The judge refused a client's record from `slot` for `actor`'s class: counted, said once per class (the first slot named).
void NoteClientRecordRefused(void* actor, uint8_t slot);

// True when `cls` is a whole-class claim or descends from one. Cheap after the first call per class.
bool ClassOwned(void* cls);

// The fields of `actor`'s class that some lane owns, of either scope; empty for most classes. Cheap after the first call per class.
std::vector<ue_wrap::save_record::RecordField> OwnedFieldsFor(void* actor);
// Only the EveryPeer ones: what a client keeps against the host's record.
std::vector<ue_wrap::save_record::RecordField> EveryPeerFieldsFor(void* actor);

// A peer's keep of a lane's own fields against a record (prop_save_data::TryApply) reports here: the keep replaced `replaced`
// elements of `slot`'s record for `actor`'s class (`slot` is the sender: a client's, or 0 for the host's record on a client;
// counted per class, one log line per (slot, class) pair, at most 32 pairs), or could not be made for want of this peer's own
// value (a refused record).
// OnDisconnect prints the session's counts.
void NoteKept(void* actor, uint8_t slot, uint32_t replaced);
// True the first time `slot` is refused for this class (the caller says it once per pair, at most 32 pairs).
bool NoteCaptureFailed(void* actor, uint8_t slot);

// The resolved answers are keyed by UClass pointer, which a level change can recycle: dropped at disconnect, with the
// counters (their line printed first).
void OnDisconnect();

// The boot selftest of the keep's rule (ue_wrap::save_record::KeepFields) on fixed records: a forged value, empty groups,
// a group longer than the address, an address the receiver lacks. False, after logging each failed check.
bool RunKeepSelftest();

}  // namespace coop::prop_record_claims
