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

// The listing's own, set when the group is ready and dropped when a class is unlisted (class_ready).
void*   g_reelBaseCls = nullptr;  // Aprop_reel_C -- the slot lane's class test
int32_t g_offReelBig   = -1;
int32_t g_offReelSmall = -1;
void*   g_updFn        = nullptr;

class_ready::Group* g_group = nullptr;

// The unit and the reel are loaded, and again each time either is listed anew (class_ready).
bool OnReady(void*, void* const* classes) {
    void* const unitCls = classes[0];
    g_reelBaseCls = classes[1];
    int32_t big   = R::FindPropertyOffset(unitCls, L"reelBig");
    int32_t small = R::FindPropertyOffset(unitCls, L"reelSmall");
    if (big < 0)   { UE_LOGW("tape_caddy: reelBig offset not found -- fallback 0x0288");   big = 0x0288; }
    if (small < 0) { UE_LOGW("tape_caddy: reelSmall offset not found -- fallback 0x028C"); small = 0x028C; }
    g_updFn = R::FindFunction(unitCls, L"upd");
    if (!g_updFn) UE_LOGW("tape_caddy: upd() not found on wallunit_tapes_C -- slot repaint disabled");
    g_offReelBig = big;
    g_offReelSmall = small;
    UE_LOGI("tape_caddy: resolved (reelBig=0x%X reelSmall=0x%X upd=%p)", g_offReelBig, g_offReelSmall, g_updFn);
    return true;
}

void OnGone(void*) {
    g_reelBaseCls = nullptr;
    g_offReelBig = g_offReelSmall = -1;
    g_updFn = nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"wallunit_tapes_C", L"prop_reel_C"};
        g_group = class_ready::Watch(kNames, 2, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

void* Instance() {
    if (!class_ready::IsReady(g_group)) return nullptr;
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
