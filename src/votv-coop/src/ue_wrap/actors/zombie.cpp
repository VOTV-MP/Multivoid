// ue_wrap/actors/zombie.cpp -- see ue_wrap/actors/zombie.h.

#include "ue_wrap/actors/zombie.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::zombie {
namespace {

namespace R = reflection;

// The `boney` flag's byte and bit mask, resolved once per class (a class without it is held too, as byte -1): the
// family has a dozen classes and a swing at each asks again.
struct BoolSlot {
    int32_t byteOff = -1;
    uint8_t mask = 0;
};

bool IsBoney(void* obj) {
    static ObjKeyedCache<BoolSlot, 16> sSlots;
    void* cls = R::ClassOf(obj);
    if (!cls) return false;
    const BoolSlot* held = sSlots.Find(cls);
    if (!held) {
        BoolSlot slot;
        if (!R::FindBoolProperty(cls, L"boney", slot.byteOff, slot.mask) || slot.byteOff < 0) slot = BoolSlot{};
        held = &sSlots.Insert(cls, slot);
    }
    return held->byteOff >= 0 && (*(static_cast<const uint8_t*>(obj) + held->byteOff) & held->mask) != 0;
}

// The `headArmor` float's offset, resolved once per class like `boney` (-1 where a class lacks it).
int32_t HeadArmorOffset(void* obj) {
    static ObjKeyedCache<int32_t, 16> sOffsets;
    void* cls = R::ClassOf(obj);
    if (!cls) return -1;
    const int32_t* held = sOffsets.Find(cls);
    if (!held) held = &sOffsets.Insert(cls, R::FindPropertyOffset(cls, L"headArmor"));
    return *held;
}

}  // namespace

const wchar_t* PlayHitFeedback(void* zombie, const FVector& hitLoc) {
    if (!zombie || !R::IsLive(zombie)) return nullptr;
    const int32_t armorOff = HeadArmorOffset(zombie);
    const bool armored = armorOff >= 0 &&
                         *reinterpret_cast<const float*>(static_cast<const uint8_t*>(zombie) + armorOff) > 0.f;
    const wchar_t* name = armored ? L"hitHeadArmor" : IsBoney(zombie) ? L"hitBoney" : L"hitFlesh";
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(zombie), name);
    ParamFrame f(fn);
    if (!fn || !f.valid()) return nullptr;
    f.Set<FVector>(L"InputPin", hitLoc);
    return Call(zombie, f) ? name : nullptr;
}

}  // namespace ue_wrap::zombie
