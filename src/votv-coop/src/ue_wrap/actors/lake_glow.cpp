// ue_wrap/actors/lake_glow.cpp -- see ue_wrap/actors/lake_glow.h.

#include "ue_wrap/actors/lake_glow.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::lake_glow {
namespace {

namespace R = reflection;

void* g_cls = nullptr;
int32_t g_offActive = -1;
void* g_setActiveFn = nullptr;
bool g_failSaid = false;

}  // namespace

bool EnsureResolved() {
    if (g_cls && g_offActive >= 0 && g_setActiveFn) return true;
    void* const cls = object_index::ClassByName(L"lakeglow_C");
    if (!cls) return false;
    g_offActive = R::FindPropertyOffset(cls, L"isActive");
    g_setActiveFn = R::FindFunction(cls, L"SetActive");
    if (g_offActive < 0 || !g_setActiveFn) {
        if (!g_failSaid) {
            g_failSaid = true;
            UE_LOGE("lake_glow: lakeglow_C's isActive (%d) or SetActive (%p) did not resolve -- the glow stays out of "
                    "the sync", g_offActive, g_setActiveFn);
        }
        return false;
    }
    g_cls = cls;
    UE_LOGI("lake_glow: resolved lakeglow_C=%p isActive@0x%04X SetActive=%p", cls, g_offActive, g_setActiveFn);
    return true;
}

uint64_t ResolvedCount() { return g_cls ? 1u : 0u; }

bool IsLakeGlow(void* obj) {
    if (!obj || !g_cls) return false;
    void* const cls = R::ClassOf(obj);
    return cls && R::IsDescendantOfAny(cls, &g_cls, 1);
}

std::wstring GetNameKey(void* actor) { return actor ? R::ToString(R::NameOf(actor)) : std::wstring(); }

bool TryReadActive(void* actor, bool& out) {
    if (!IsLakeGlow(actor) || g_offActive < 0) return false;
    out = *reinterpret_cast<const bool*>(static_cast<const char*>(actor) + g_offActive);
    return true;
}

bool ApplyActive(void* actor, bool on) {
    if (!IsLakeGlow(actor) || !R::IsLive(actor)) return false;
    ParamFrame f(g_setActiveFn);
    if (!f.valid() || !f.Set<bool>(L"activate", on)) return false;
    return Call(actor, f);
}

}  // namespace ue_wrap::lake_glow
