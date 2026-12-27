// ue_wrap/core/slot_id.h -- an object's identity in GUObjectArray, apart so that a header which only keeps one includes
// this and not the whole reflection surface. Part of ue_wrap::reflection, whose header includes this one.

#pragma once

#include <cstdint>

namespace ue_wrap::reflection {

// An object's place in GUObjectArray: the slot's index and the slot's serial as taken. The two name one object for good: a
// successor born in the slot, at the same address even, holds another serial. A holder that keeps an object across tasks
// keeps its SlotId; a default one names nothing. The constructors keep it no aggregate, so a bare int never slips into one
// through braces.
struct SlotId {
    int32_t index = -1;
    int32_t serial = 0;
    constexpr SlotId() = default;
    constexpr SlotId(int32_t slotIndex, int32_t slotSerial) : index(slotIndex), serial(slotSerial) {}
    bool Valid() const { return index >= 0; }
    friend bool operator==(const SlotId&, const SlotId&) = default;
};

}  // namespace ue_wrap::reflection
