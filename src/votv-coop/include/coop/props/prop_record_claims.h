// coop/props/prop_record_claims.h -- what a lane owns of a prop's save record (coop/props/prop_save_data).
//
// A lane that already carries a prop's state declares what it owns, from its own Install, and the record lane then
// stays out of it. Two lanes writing one field is the parallel path RULE 2 forbids, and the owning lane is the one that
// can hold the field properly: it has the compare-and-swap, the conflict window and the per-verb dirty mark that a
// record cannot have. Declared at the owner, so a lane that gains a field says so where it lives. Two sizes of claim:
//   - the WHOLE CLASS: the record lane neither captures nor applies it;
//   - FIELDS of a class's record: the record lane carries the class, and a client's record intent never writes those
//     fields on the host (prop_save_data keeps the host's own values there).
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

// These fields of the class's record are the lane's. Idempotent the same way; fields declared in separate calls add up.
void DeclareFieldsOwnedElsewhere(const wchar_t* className, std::initializer_list<ue_wrap::save_record::RecordField> fields);

// True when `cls` is a whole-class claim or descends from one. Cheap after the first call per class.
bool ClassOwned(void* cls);

// The fields of `actor`'s class that some lane owns; empty for most classes. Cheap after the first call per class.
std::vector<ue_wrap::save_record::RecordField> OwnedFieldsFor(void* actor);

// The host's keep of a lane's own fields against a client's record intent (prop_save_data::TryApply) reports here: the
// keep replaced `replaced` elements of `slot`'s record for `actor`'s class (counted per class, one log line per
// (slot, class) pair, at most 32 pairs), or could not be made for want of the host's own value (a refused record).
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
