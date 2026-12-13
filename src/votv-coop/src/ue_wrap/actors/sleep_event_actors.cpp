// ue_wrap/actors/sleep_event_actors.cpp -- see ue_wrap/actors/sleep_event_actors.h.

#include "ue_wrap/actors/sleep_event_actors.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::sleep_event_actors {
namespace {

namespace R = reflection;

void* FirstOf(const wchar_t* cls) {
    void* found[1] = {};
    return world_instances::Find(cls, found, 1) > 0 ? found[0] : nullptr;
}

template <class T>
const T* FieldOf(void* obj, const wchar_t* prop) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), prop) : -1;
    return off >= 0 ? reinterpret_cast<const T*>(static_cast<const char*>(obj) + off) : nullptr;
}

void* ObjectAt(void* obj, const wchar_t* prop) {
    void* const* const at = FieldOf<void*>(obj, prop);
    void* const v = at ? *at : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

struct FArrayRaw {
    void* Data;
    int32_t Num;
    int32_t Max;
};

}  // namespace

void* FirstBedEvent() { return FirstOf(L"bedEvent_C"); }
void* FirstTreehouseSleep() { return FirstOf(L"event_arirTreehouseSleep_C"); }

bool TreehousePillowAt(FVector& out) {
    void* const pillow = ObjectAt(FirstOf(L"treehouse_C"), L"spawnPillow4_5");
    if (!pillow || !engine::TryGetComponentLocation(pillow, out)) return false;
    out.Z += 100.f;
    return true;
}

bool MoveBed(void* bed, const FVector& at, const FRotator& rot) {
    if (!bed || !R::IsLive(bed)) return false;
    if (!engine::SetActorLocation(bed, at) || !engine::SetActorRotation(bed, rot)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bed), L"setPropProps"));
    if (!f.valid() || !f.Set<bool>(L"static", false) || !f.Set<bool>(L"frozen", false) || !f.Set<bool>(L"active", false) ||
        !f.Set<bool>(L"sleeping", false))
        return false;
    return Call(bed, f);
}

bool FirstDreamer(Dreamer& out) {
    const FArrayRaw* const a = FieldOf<FArrayRaw>(world_singleton::Gamemode(), L"dreamers");
    if (!a || !a->Data) return false;
    for (int32_t i = 0; i < a->Num; ++i) {
        void* const d = static_cast<void* const*>(a->Data)[i];
        if (!d || !R::IsLive(d)) continue;
        void* const dream = ObjectAt(d, L"dream");
        const int32_t* const day = FieldOf<int32_t>(d, L"day");
        if (!dream || !day) return false;
        out.actor = d;
        out.dream = R::ToString(R::NameOf(dream));
        out.day = *day;
        return true;
    }
    return false;
}

}  // namespace ue_wrap::sleep_event_actors
