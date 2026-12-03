// coop/items/item_contents_classes.cpp -- see item_contents_classes.h.

#include "item_contents_classes.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/reflection.h"

#include <cmath>
#include <cwchar>

namespace coop::item_contents::detail {
namespace {

namespace SR = ue_wrap::save_record;
namespace B  = ue_wrap::bucket;
using SR::RecordGroup;

// The values of the classes: gascan maxFuel 100, mini 256, big 10000 with a default of 0, big_full 10000 (prop_gascan*.cpp);
// a cement bag's maxUnits 50 and a concrete bucket's units 20 (prop_cementBag.cpp, prop_concreteBucket.cpp:8, :576).
const ClassRow kRows[] = {
    {L"prop_gascan_C",          Kind::GasCan,         RecordGroup::Floats, 1, 0, 100.f,   100.f},
    {L"prop_gascan_mini_C",     Kind::GasCan,         RecordGroup::Floats, 1, 0, 256.f,   256.f},
    {L"prop_gascan_big_C",      Kind::GasCan,         RecordGroup::Floats, 1, 0, 10000.f, 0.f},
    {L"prop_gascan_big_full_C", Kind::GasCan,         RecordGroup::Floats, 1, 0, 10000.f, 10000.f},
    {L"prop_cementBag_C",       Kind::Bag,            RecordGroup::Ints,   0, 0, 50.f,    50.f},
    {L"prop_concreteBucket_C",  Kind::ConcreteBucket, RecordGroup::Ints,   0, 0, 20.f,    20.f},
};

}  // namespace

const ClassRow* RowOfClass(const std::wstring& className) {
    for (const ClassRow& r : kRows)
        if (::_wcsicmp(className.c_str(), r.cls) == 0) return &r;
    return nullptr;
}

const ClassRow* RowOfActor(void* actor) {
    return actor ? RowOfClass(ue_wrap::reflection::ClassNameOf(actor)) : nullptr;
}

bool ReadActor(void* actor, const ClassRow& row, float& value) {
    switch (row.kind) {
    case Kind::GasCan:
        return ue_wrap::gas_can::ReadAmount(actor, value);
    case Kind::Bag: {
        int32_t units = 0, maxUnits = 0;
        if (!B::ReadBag(actor, units, maxUnits)) return false;
        value = static_cast<float>(units);
        return true;
    }
    case Kind::ConcreteBucket: {
        B::Concrete c;
        if (!B::ReadConcrete(actor, c)) return false;
        value = static_cast<float>(c.units);
        return true;
    }
    }
    return false;
}

bool WriteActor(void* actor, const ClassRow& row, float value) {
    switch (row.kind) {
    case Kind::GasCan:
        return ue_wrap::gas_can::WriteAmount(actor, value);
    case Kind::Bag:
        return B::WriteBagUnits(actor, static_cast<int32_t>(std::lround(value)));
    case Kind::ConcreteBucket: {
        B::Concrete c;
        return B::ReadConcrete(actor, c) &&
               B::WriteConcrete(actor, static_cast<int32_t>(std::lround(value)), c.dryTimer, c.dry);
    }
    }
    return false;
}

bool ReadRecord(const SR::SaveRecord& rec, const ClassRow& row, float& value) {
    if (row.group == RecordGroup::Floats) {
        if (row.outer >= rec.floats.size() || row.first >= rec.floats[row.outer].size()) return false;
        value = rec.floats[row.outer][row.first];
        return true;
    }
    if (row.outer >= rec.ints.size() || row.first >= rec.ints[row.outer].size()) return false;
    value = static_cast<float>(rec.ints[row.outer][row.first]);
    return true;
}

bool WriteRecord(SR::SaveRecord& rec, const ClassRow& row, float value) {
    if (row.group == RecordGroup::Floats) {
        if (row.outer >= rec.floats.size() || row.first >= rec.floats[row.outer].size()) return false;
        rec.floats[row.outer][row.first] = value;
        return true;
    }
    if (row.outer >= rec.ints.size() || row.first >= rec.ints[row.outer].size()) return false;
    rec.ints[row.outer][row.first] = static_cast<int32_t>(std::lround(value));
    return true;
}

bool WriteInventory(const std::wstring& key, const ClassRow& row, float value) {
    if (row.group == RecordGroup::Floats) return ue_wrap::inventory::WriteFloatByKey(key, row.outer, row.first, value);
    return ue_wrap::inventory::WriteIntByKey(key, row.outer, row.first, static_cast<int32_t>(std::lround(value)));
}

bool Plausible(float value) { return std::isfinite(value); }

float Bound(const ClassRow& row, float value) {
    if (!(value > 0.f)) return 0.f;   // also a NaN
    return value > row.max ? row.max : value;
}

}  // namespace coop::item_contents::detail
