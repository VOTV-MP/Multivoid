// ue_wrap/devices/atv_passenger_seat.cpp -- see ue_wrap/devices/atv_passenger_seat.h.

#include "ue_wrap/devices/atv_passenger_seat.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::atv_passenger_seat {
namespace {

namespace R = reflection;

constexpr float kGetOffCm = 120.f;     // the box's get-off point, from its centre
constexpr float kGetOffDeg = 90.f;     // to the ATV's right

// The sit box's class and the offsets of the three fields its construction script reads, looked up once per class. A field the
// class does not have is kept as a miss (-1) too, so a later box does not walk the class's properties again.
struct BoxClass {
    CachedObjRef cls;
    int32_t distance = -1;
    int32_t getoffAngle = -1;
    int32_t enableIcon = -1;
};

BoxClass g_boxClass;

// A world whose map holds no chair has not loaded the class, so it is loaded here, outside the tick's load budget: the seat is
// granted already and the sit is made in this call.
const BoxClass* BoxClassNow() {
    if (g_boxClass.cls.Alive()) return &g_boxClass;
    void* const cls = class_resolve::ResolveClass(L"sitBox_C", class_resolve::AnyFamily(), class_resolve::Load::Immediate).cls;
    if (!cls) return nullptr;
    g_boxClass.cls.Set(cls);
    g_boxClass.distance = R::FindPropertyOffset(cls, L"distance");
    g_boxClass.getoffAngle = R::FindPropertyOffset(cls, L"getoffAngle");
    g_boxClass.enableIcon = R::FindPropertyOffset(cls, L"enableIcon");
    return &g_boxClass;
}

template <class T>
void WriteAt(void* obj, int32_t offset, const T& v) {
    if (offset >= 0 && obj && R::IsLive(obj)) std::memcpy(static_cast<uint8_t*>(obj) + offset, &v, sizeof(T));
}

}  // namespace

void* SpawnSitBox(void* atv, const FVector& loc, const FRotator& rot) {
    const BoxClass* const bc = BoxClassNow();
    if (!bc || !atv || !R::IsLive(atv)) return nullptr;
    void* box = engine::BeginDeferredSpawn(bc->cls.Get(), loc, rot);
    if (!box) return nullptr;
    // Read by the box's construction script, which the finish runs: the get-off point's angle and distance.
    WriteAt(box, bc->distance, kGetOffCm);
    WriteAt(box, bc->getoffAngle, kGetOffDeg);
    WriteAt(box, bc->enableIcon, false);
    if (!engine::FinishDeferredSpawn(box, loc, rot)) return nullptr;
    if (!engine::AttachActorToActorKeepWorld(box, atv, /*weld*/false)) {
        UE_LOGW("atv_passenger_seat: the sit box did not attach to ATV %p", atv);
        engine::DestroyActor(box);
        return nullptr;
    }
    return box;
}

bool Sit(void* player, void* atv, void* box) {
    if (!player || !atv || !box || !R::IsLive(player)) return false;
    void* f = R::FindDispatchFunctionCached(R::ClassOf(player), L"sit");
    ParamFrame pf(f);
    return f && pf.valid() && pf.Set<void*>(L"actor", atv) && pf.Set<void*>(L"component", nullptr) &&
           pf.Set<void*>(L"place", box) && Call(player, pf);
}

bool Unsit(void* player) {
    if (!player || !R::IsLive(player)) return false;
    void* f = R::FindDispatchFunctionCached(R::ClassOf(player), L"unsit");
    ParamFrame pf(f);
    return f && pf.valid() && Call(player, pf);
}

}  // namespace ue_wrap::atv_passenger_seat
