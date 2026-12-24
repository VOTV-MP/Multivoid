// ue_wrap/actors/zombie.cpp -- see ue_wrap/actors/zombie.h.

#include "ue_wrap/actors/zombie.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_timeline.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ue_wrap::zombie {
namespace {

namespace P = profile;
namespace R = reflection;

// The AnimBP the family's BeginPlay casts its mesh's animation instance to.
constexpr const wchar_t* kAnimClass = L"kerfurOmegaV1_Skeleton_AnimBlueprint_Child_C";

R::InstanceOffset g_anim{L"anim"};

// A live object in the pointer slot `off` bytes into `base`, or null.
void* LiveAt(void* base, size_t off) {
    void* p = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return (p && R::IsLive(p)) ? p : nullptr;
}

// Says a step failed, once per step for this zombie's class (keyed by the class's name, which a world change
// does not move; the family has a dozen classes).
void Failed(void* zombie, const char* step) {
    struct Seen {
        R::FName    cls;
        const char* step;
    };
    static Seen seen[32];
    static int count = 0;
    const R::FName& name = R::NameOf(R::ClassOf(zombie));
    for (int i = 0; i < count; ++i)
        if (seen[i].cls.ComparisonIndex == name.ComparisonIndex && seen[i].cls.Number == name.Number &&
            std::strcmp(seen[i].step, step) == 0)
            return;
    if (count < 32) seen[count++] = Seen{name, step};
    UE_LOGW("zombie: %ls mirror presentation step '%s' did not run", R::ClassNameOf(zombie).c_str(), step);
}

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

R::InstanceOffset g_skins{L"randomZombieSkin"};
R::InstanceOffset g_worn{L"SkeletalMesh"};
R::InstanceOffset g_riseTimeline{L"riseTL"};
R::BoolOffset     g_risen{L"risen"};
R::BoolOffset     g_hidden{L"bHidden"};
R::BoolOffset     g_animRise{L"rise"};

// A TArray of object pointers, as the engine lays it out.
struct ObjectArray {
    void* const* data;
    int32_t num, max;
};
constexpr int32_t kMaxSkins = 256;   // past it the header is not a skin list

ObjectArray Skins(void* zombie) {
    const int32_t off = g_skins.Of(zombie);
    ObjectArray a{};
    if (off >= 0) std::memcpy(&a, static_cast<const uint8_t*>(zombie) + off, sizeof(a));
    return a.data && a.num > 0 && a.num <= kMaxSkins ? a : ObjectArray{};
}

bool Flag(R::BoolOffset& which, void* obj) {
    int32_t off = -1;
    uint8_t mask = 0;
    return which.Of(obj, off, mask) && (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

}  // namespace

bool IsZombie(void* actor) {
    void* base = actor ? object_index::ClassByName(P::name::NpcClass_Zombie) : nullptr;
    return base && R::IsDescendantOfAny(R::ClassOf(actor), &base, 1);
}

bool IsRisen(void* zombie) { return Flag(g_risen, zombie); }

bool IsHidden(void* zombie) { return Flag(g_hidden, zombie); }

int SkinIndex(void* zombie) {
    void* mesh = LiveAt(zombie, P::off::ACharacter_Mesh);
    const int32_t off = mesh ? g_worn.Of(mesh) : -1;
    void* worn = off >= 0 ? LiveAt(mesh, static_cast<size_t>(off)) : nullptr;
    const ObjectArray skins = Skins(zombie);
    for (int32_t i = 0; worn && i < skins.num; ++i)
        if (skins.data[i] == worn) return i;
    return -1;
}

bool WearSkin(void* zombie, int index) {
    void* mesh = LiveAt(zombie, P::off::ACharacter_Mesh);
    const ObjectArray skins = Skins(zombie);
    if (!mesh || index < 0 || index >= skins.num || !skins.data[index] || !R::IsLive(skins.data[index])) return false;
    return engine::SetSkeletalMesh(mesh, skins.data[index]) && ApplyBeginPlayPresentation(zombie);
}

bool StartRise(void* zombie) {
    const int32_t animOff = g_anim.Of(zombie), tlOff = g_riseTimeline.Of(zombie);
    // No animation of the family's kind (the deer): the mesh comes up all the same.
    void* anim = animOff >= 0 ? LiveAt(zombie, static_cast<size_t>(animOff)) : nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    if (anim && g_animRise.Of(anim, off, mask)) static_cast<uint8_t*>(anim)[off] |= mask;
    void* timeline = tlOff >= 0 ? LiveAt(zombie, static_cast<size_t>(tlOff)) : nullptr;
    if (engine_timeline::PlayFromStart(timeline)) return true;
    Failed(zombie, "riseTL");
    return false;
}

bool ApplyBeginPlayPresentation(void* zombie) {
    if (!zombie || !R::IsLive(zombie)) return false;
    void* mesh = LiveAt(zombie, P::off::ACharacter_Mesh);
    void* anim = mesh ? LiveAt(mesh, P::off::USkeletalMesh_AnimScriptInstance) : nullptr;
    void* base = object_index::ClassByName(kAnimClass);
    void* animCls = anim ? R::ClassOf(anim) : nullptr;
    // The cast fails in the game when the mesh runs no animation blueprint of the family's class: nothing to do.
    if (!animCls || !base || !R::IsDescendantOfAny(animCls, &base, 1)) return true;

    const int32_t off = g_anim.Of(zombie);
    if (off < 0) {
        Failed(zombie, "anim");
        return false;
    }
    *reinterpret_cast<void**>(static_cast<uint8_t*>(zombie) + off) = anim;

    void* fn = R::FindDispatchFunctionCached(R::ClassOf(zombie), L"setRandomAnimation");
    ParamFrame f(fn);
    if (!fn || !f.valid() || !Call(zombie, f)) {
        Failed(zombie, "setRandomAnimation");
        return false;
    }
    return true;
}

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
