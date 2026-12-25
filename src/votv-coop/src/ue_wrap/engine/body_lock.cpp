// ue_wrap/engine/body_lock.cpp -- see ue_wrap/engine/body_lock.h.

#include "ue_wrap/engine/body_lock.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

constexpr uint8_t kSixAxes = 1;  // EDOFMode::SixDOF
constexpr int kBits = 6;
constexpr const wchar_t* kBitNames[kBits] = {L"bLockXTranslation", L"bLockYTranslation", L"bLockZTranslation",
                                             L"bLockXRotation", L"bLockYRotation", L"bLockZRotation"};

// The settings inside UPrimitiveComponent's BodyInstance, from the component's start.
struct Layout {
    int32_t mode = -1;
    int32_t at[kBits] = {};
    uint8_t mask[kBits] = {};
    bool    ok = false;
};

const Layout& LockLayout() {
    static const Layout s_layout = [] {
        Layout l;
        void* const cls = R::FindClass(P::name::PrimitiveComponentClass);
        void* const body = cls ? R::PropertyInnerStruct(cls, L"BodyInstance") : nullptr;
        const int32_t base = cls ? R::FindPropertyOffset(cls, L"BodyInstance") : -1;
        const int32_t mode = body ? R::FindPropertyOffset(body, L"DOFMode") : -1;
        l.ok = base >= 0 && mode >= 0;
        l.mode = base + mode;
        for (int i = 0; l.ok && i < kBits; ++i) {
            int32_t at = -1;
            l.ok = R::FindBoolProperty(body, kBitNames[i], at, l.mask[i]) && at >= 0 && l.mask[i];
            l.at[i] = base + at;
        }
        if (!l.ok) UE_LOGE("body_lock: the body's axis lock did not resolve (BodyInstance@%d DOFMode@%d)", base, mode);
        return l;
    }();
    return s_layout;
}

void WriteBits(void* component, const Layout& l, uint8_t bits) {
    auto* const base = static_cast<uint8_t*>(component);
    for (int i = 0; i < kBits; ++i) {
        uint8_t& byte = base[l.at[i]];
        byte = (bits >> i) & 1 ? static_cast<uint8_t>(byte | l.mask[i]) : static_cast<uint8_t>(byte & ~l.mask[i]);
    }
}

// The one engine call that makes the joint of the settings, or takes it away.
bool SetMode(void* component, uint8_t mode) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), L"SetConstraintMode");
    ParamFrame f(fn);
    return fn && f.valid() && f.SetRaw(L"ConstraintMode", &mode, sizeof(mode)) && Call(component, f);
}

bool Lockable(void* component) {
    static void* const s_skinned = R::FindClass(P::name::SkinnedMeshComponentClass);
    return component && R::IsLive(component) && s_skinned && !R::IsDescendantOfAny(R::ClassOf(component), &s_skinned, 1) &&
           LockLayout().ok;
}

}  // namespace

bool ReadBodyLock(void* component, BodyLockSaved& out) {
    UE_ASSERT_GAME_THREAD("body_lock::ReadBodyLock");
    if (!Lockable(component)) return false;
    const Layout& l = LockLayout();
    const auto* const base = static_cast<const uint8_t*>(component);
    out.mode = base[l.mode];
    out.bits = 0;
    for (int i = 0; i < kBits; ++i)
        if (base[l.at[i]] & l.mask[i]) out.bits = static_cast<uint8_t>(out.bits | (1u << i));
    return true;
}

bool LockBody(void* component) {
    UE_ASSERT_GAME_THREAD("body_lock::LockBody");
    if (!Lockable(component)) return false;
    WriteBits(component, LockLayout(), 0x3F);
    return SetMode(component, kSixAxes);
}

bool UnlockBody(void* component, const BodyLockSaved& saved) {
    UE_ASSERT_GAME_THREAD("body_lock::UnlockBody");
    if (!Lockable(component)) return false;
    WriteBits(component, LockLayout(), saved.bits);
    return SetMode(component, saved.mode);
}

}  // namespace ue_wrap::engine
