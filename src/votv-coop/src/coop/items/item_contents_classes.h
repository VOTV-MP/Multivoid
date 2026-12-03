// coop/items/item_contents_classes.h -- the classes whose contents the host counts, and where each keeps its number.
//
// Co-located private header of coop/items/item_contents: not an API. One row per class, by the class's exact name (a subclass
// with its own contents, the funny gas can whose tank is zero, is out of the table and so out of the count). A record's gate
// is REFUSE-WHOLE for every row below: each class's record carries, beside the base prop fields its spawn row owns, its one
// counted number and nothing else the client owns (gas can: floats[1][0], getData/loadData prop_gascan.cpp; cement bag and
// concrete bucket: ints[0][0]), so a record whose number the host does not accept is refused whole, and the sender is sent the
// host's row. A class that carried another client-owned field would be KEEP-FIELD (the record-field-mask keep shape,
// prop_record_claims) and its row would say so.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::item_contents::detail {

enum class Kind : uint8_t { GasCan, Bag, ConcreteBucket };

struct ClassRow {
    const wchar_t* cls;
    Kind kind;
    ue_wrap::save_record::RecordGroup group;   // Floats or Ints
    uint8_t outer, first;                      // the number's address in the record: group[outer][first]
    float max;                                 // the class's own maximum: a claim past it is bounded to it
    float def;                                 // the class default: a fresh item holds this
};

// The row of a record's or an actor's class, by exact name (case-insensitive); null for a class that is not counted.
const ClassRow* RowOfClass(const std::wstring& className);
const ClassRow* RowOfActor(void* actor);

// The number of a live actor, and the number written to it (a concrete bucket and a bag hold whole units). False when the
// actor does not read or write as the row's class.
bool ReadActor(void* actor, const ClassRow& row, float& value);
bool WriteActor(void* actor, const ClassRow& row, float value);

// The number of a record, and the number written into a record. False when the record is short at the address.
bool ReadRecord(const ue_wrap::save_record::SaveRecord& rec, const ClassRow& row, float& value);
bool WriteRecord(ue_wrap::save_record::SaveRecord& rec, const ClassRow& row, float value);

// The number written into the record of `key` in this machine's own inventory; false when none holds the key.
bool WriteInventory(const std::wstring& key, const ClassRow& row, float value);

// A number a record or a claim brings, held to the row: finite, not below zero, not above the class maximum.
float Bound(const ClassRow& row, float value);
bool Plausible(float value);

}  // namespace coop::item_contents::detail
