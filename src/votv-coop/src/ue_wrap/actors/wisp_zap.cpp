// ue_wrap/actors/wisp_zap.cpp -- see ue_wrap/actors/wisp_zap.h.

#include "ue_wrap/actors/wisp_zap.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace ue_wrap::wisp_zap {
namespace {

namespace R = reflection;

void* g_cls = nullptr;
void* g_pointCls = nullptr;
int32_t g_offTarget = -1;
bool g_failSaid = false;

// The zap's class loads with its first Wisp; a shown zap loads it, outside the per-tick budget. A level change can
// unload a Blueprint class, so both classes are asked for at every shown zap (the resolver keeps them per world) and
// the offset is read again when the class is another.
bool Resolve() {
    void* const cls = item_spawn::LoadedClass(kZapClass);
    void* const point = item_spawn::LoadedClass(L"TargetPoint");
    if (!cls || !point) return false;
    if (cls != g_cls || g_offTarget < 0) g_offTarget = R::FindPropertyOffset(cls, L"target");
    g_cls = cls;
    g_pointCls = point;
    if (g_offTarget >= 0) return true;
    if (!g_failSaid) {
        g_failSaid = true;
        UE_LOGE("wisp_zap: hoelUfoAttack_C's target did not resolve");
    }
    return false;
}

void* g_pendingPoint = nullptr;
void SetTarget(void* /*ctx*/, void* zap) { std::memcpy(static_cast<char*>(zap) + g_offTarget, &g_pendingPoint, sizeof(void*)); }

}  // namespace

bool IsZap(void* obj) {
    static void* s_cls = nullptr;
    static uint64_t s_listing = 0;
    if (!obj) return false;
    // The class pointer is kept while the index lists the same class object under it; a class unloaded and loaded
    // again answers another listing id, and the name is asked again. Until a Wisp loads the class, each call asks.
    if (!s_cls || object_index::ClassListingId(s_cls) != s_listing) {
        s_cls = object_index::ClassByName(kZapClass);
        s_listing = s_cls ? object_index::ClassListingId(s_cls) : 0;
    }
    if (!s_cls) return false;
    void* const cls = R::ClassOf(obj);
    return cls && R::IsDescendantOfAny(cls, &s_cls, 1);
}

void* SpawnShow(const FVector& from, const FVector& to) {
    if (!Resolve()) return nullptr;
    void* const point = engine::SpawnActor(g_pointCls, to);
    if (!point) return nullptr;
    engine::SetActorLifeSpan(point, 3.f);
    g_pendingPoint = point;
    void* const zap = engine::SpawnActor(g_cls, from, false, &SetTarget);
    g_pendingPoint = nullptr;
    return zap;
}

}  // namespace ue_wrap::wisp_zap
