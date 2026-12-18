// ue_wrap/desk/tape_caddy.cpp -- see ue_wrap/desk/tape_caddy.h. Offsets resolved from the
// live classes via reflection (version-portable); the Alpha 0.9.0-n values are
// logged fallbacks (wallunit reelBig 0x0288 / reelSmall 0x028C).

#include "ue_wrap/desk/tape_caddy.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::tape_caddy {
namespace {

namespace R = reflection;

// Resolved when the classes load, and again if they load again (class_ready).
void*   g_unitCls     = nullptr;  // Awallunit_tapes_C
void*   g_reelBaseCls = nullptr;  // Aprop_reel_C -- the slot lane's class test
int32_t g_offReelBig   = -1;
int32_t g_offReelSmall = -1;
void*   g_updFn        = nullptr;
bool    g_resolved     = false;

// The classes class_ready announced last, each the one it was told about (never a read by name, which answers the first
// of two classes of one name still standing).
void* g_heardUnit = nullptr;
void* g_heardReel = nullptr;

// Resolves once both classes have been announced: the one loaded second finds the other already heard. The same classes
// already resolved leave it a no-op.
void Resolve() {
    void* const unitCls = g_heardUnit;
    void* const reelCls = g_heardReel;
    if (!unitCls || !reelCls) return;
    if (g_resolved && unitCls == g_unitCls && reelCls == g_reelBaseCls) return;
    int32_t big   = R::FindPropertyOffset(unitCls, L"reelBig");
    int32_t small = R::FindPropertyOffset(unitCls, L"reelSmall");
    if (big < 0)   { UE_LOGW("tape_caddy: reelBig offset not found -- fallback 0x0288");   big = 0x0288; }
    if (small < 0) { UE_LOGW("tape_caddy: reelSmall offset not found -- fallback 0x028C"); small = 0x028C; }
    void* updFn = R::FindFunction(unitCls, L"upd");
    if (!updFn) UE_LOGW("tape_caddy: upd() not found on wallunit_tapes_C -- slot repaint disabled");
    g_unitCls = unitCls; g_reelBaseCls = reelCls;
    g_offReelBig = big; g_offReelSmall = small;
    g_updFn = updFn;
    g_resolved = true;
    UE_LOGI("tape_caddy: resolved (reelBig=0x%X reelSmall=0x%X upd=%p)",
            g_offReelBig, g_offReelSmall, g_updFn);
}

// Each class's own callback (class_ready): called when that class is loaded, and again each time it loads again.
void OnUnitLoaded(void*, void* cls) { g_heardUnit = cls; Resolve(); }
void OnReelLoaded(void*, void* cls) { g_heardReel = cls; Resolve(); }

}  // namespace

bool EnsureResolved() {
    if (g_resolved) return true;
    static bool s_asked = false;
    if (!s_asked)
        s_asked = class_ready::WhenLoaded(L"wallunit_tapes_C", &OnUnitLoaded, nullptr) &&
                  class_ready::WhenLoaded(L"prop_reel_C", &OnReelLoaded, nullptr);
    return g_resolved;
}

void* Instance() {
    if (!g_resolved) return nullptr;
    return world_singleton::Find(L"wallunit_tapes_C");   // the single placed unit
}

bool ReadReels(float& big, float& small) {
    void* u = Instance();
    if (!u) return false;
    big   = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(u) + g_offReelBig);
    small = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(u) + g_offReelSmall);
    return true;
}

bool WriteReel(int reel, float value) {
    void* u = Instance();
    if (!u) return false;
    const int32_t off = (reel == kReelBig) ? g_offReelBig : g_offReelSmall;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(u) + off) = value;
    return true;
}

bool CallUpd() {
    void* u = Instance();
    if (!u || !g_updFn) return false;
    ue_wrap::ParamFrame f(g_updFn);
    if (!f.valid()) return false;
    return ue_wrap::Call(u, f);
}

bool IsReelClass(void* cls) {
    if (!cls || !g_reelBaseCls) return false;
    if (cls == g_reelBaseCls) return true;
    void* base[1] = { g_reelBaseCls };
    return R::IsDescendantOfAny(cls, base, 1);
}

}  // namespace ue_wrap::tape_caddy
