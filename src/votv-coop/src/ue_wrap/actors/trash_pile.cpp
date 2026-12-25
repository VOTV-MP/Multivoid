// ue_wrap/actors/trash_pile.cpp -- see ue_wrap/actors/trash_pile.h.

#include "ue_wrap/actors/trash_pile.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

namespace ue_wrap::trash_pile {
namespace {
namespace R = ue_wrap::reflection;
}  // namespace

bool ReadAmounts(void* pile, int32_t& a, int32_t& b) {
    if (!pile || !ue_wrap::prop::IsTrashBitsPile(pile)) return false;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(pile);
    a = *reinterpret_cast<const int32_t*>(base + 0x0260);
    b = *reinterpret_cast<const int32_t*>(base + 0x0264);
    return true;
}

bool WriteAmounts(void* pile, int32_t a, int32_t b) {
    if (!pile || !ue_wrap::prop::IsTrashBitsPile(pile)) return false;
    uint8_t* base = reinterpret_cast<uint8_t*>(pile);
    *reinterpret_cast<int32_t*>(base + 0x0260) = a;
    *reinterpret_cast<int32_t*>(base + 0x0264) = b;
    return true;
}

bool CallVacuumed(void* pile) {
    if (!pile || !ue_wrap::prop::IsTrashBitsPile(pile)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(pile), L"vacuumed"));
    // The vacuum calls it with a zero location.
    return f.valid() && f.Set<FVector>(L"location", FVector{}) && Call(pile, f);
}

}  // namespace ue_wrap::trash_pile
