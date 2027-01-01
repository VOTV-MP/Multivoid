// ue_wrap/actors/swinger.cpp -- see ue_wrap/actors/swinger.h. Engine access for VOTV container
// lids (Aprop_swinger_C). The `opened` offset and the two verbs are resolved from the live class by
// name; a class they do not resolve on leaves the lane off, said once. The Key is read through
// ue_wrap::prop (a swinger IS an Aprop_C).

#include "ue_wrap/actors/swinger.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace ue_wrap::swinger {
namespace {

namespace R = reflection;

std::atomic<bool> g_resolved{false};

int32_t g_openedOff  = -1;       // Aprop_swinger_C::opened
int32_t g_lockableOff = -1;      // Aprop_swinger_C::isLockable (optional: only a drill reads it)
// Aprop_swinger_C::isVertical, isHeavy, spring and locked (optional: only a drill reads them)
int32_t g_verticalOff = -1, g_heavyOff = -1, g_springOff = -1, g_lockedOff = -1;

// A swinger class whose `opened` or verbs did not resolve: said once, asked again only for another
// class object.
void* g_failedCls = nullptr;

// prop_swinger_C as this world holds it: kept only while its slot and serial still hold it, looked up by
// name again after a world gave the class a new object. Game thread.
ue_wrap::CachedObjRef g_swingerClsRef;
void* SwingerClass() {
    if (void* c = g_swingerClsRef.Get()) return c;
    void* c = ue_wrap::object_index::ClassByName(L"prop_swinger_C");
    if (c) g_swingerClsRef.Set(c);
    return c;
}

// The verb THIS swinger runs (Open(bool Damage), Close()). IsSwinger admits any descendant, and a
// UFunction handed to ProcessEvent is the body that runs -- the engine does not re-resolve it by name --
// so a base-class pointer would run the plain door's body on a fire door, which overrides both. The
// resolve is cached by the reflection layer, keyed on the class and revalidated.
void* VerbFor(void* swinger, const wchar_t* name) {
    void* cls = swinger ? R::ClassOf(swinger) : nullptr;
    return cls ? R::FindDispatchFunctionCached(cls, name) : nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;

    // One object-index lookup a call until the class loads, which costs nothing while it has not.
    void* cls = SwingerClass();
    if (!cls || cls == g_failedCls) return false;

    const int32_t openedOff = R::FindPropertyOffset(cls, L"opened");
    void* openFn  = R::FindFunction(cls, L"Open");
    void* closeFn = R::FindFunction(cls, L"Close");
    if (openedOff < 0 || !openFn || !closeFn) {
        g_failedCls = cls;
        UE_LOGE("swinger: prop_swinger_C did not resolve by name (opened@%d Open=%p Close=%p) -- the container "
                "lane stays off for this class", openedOff, openFn, closeFn);
        return false;
    }

    g_openedOff  = openedOff;
    g_lockableOff = R::FindPropertyOffset(cls, L"isLockable");
    g_verticalOff = R::FindPropertyOffset(cls, L"isVertical");
    g_heavyOff = R::FindPropertyOffset(cls, L"isHeavy");
    g_springOff = R::FindPropertyOffset(cls, L"spring");
    g_lockedOff = R::FindPropertyOffset(cls, L"locked");
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("swinger: resolved prop_swinger_C=%p opened@0x%04X Open=%p Close=%p",
            cls, openedOff, openFn, closeFn);
    return true;
}

bool IsSwinger(void* obj) {
    if (!obj || !g_resolved.load(std::memory_order_acquire)) return false;
    void* swingerCls = SwingerClass();
    void* cls = R::ClassOf(obj);
    return swingerCls && cls && R::IsDescendantOfAny(cls, &swingerCls, 1);
}

bool TryReadLockable(void* swinger, bool& lockable) {
    if (!swinger || g_lockableOff < 0) return false;
    lockable = *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(swinger) + g_lockableOff);
    return true;
}

bool TryReadTurnsOnlyByHand(void* swinger, bool& byHand) {
    if (!swinger || g_verticalOff < 0 || g_heavyOff < 0 || g_springOff < 0 || g_lockedOff < 0) return false;
    const char* const at = reinterpret_cast<const char*>(swinger);
    byHand = !*reinterpret_cast<const bool*>(at + g_verticalOff) && !*reinterpret_cast<const bool*>(at + g_heavyOff) &&
             !*reinterpret_cast<const bool*>(at + g_lockedOff) && *reinterpret_cast<const float*>(at + g_springOff) == 0.f;
    return true;
}

bool TryReadOpen(void* swinger, bool& on) {
    if (!swinger || g_openedOff < 0) return false;
    on = *reinterpret_cast<const bool*>(
        reinterpret_cast<const char*>(swinger) + g_openedOff);
    return true;
}

bool TryReadMeshRelativeRotation(void* swinger, FRotator& out) {
    void* const mesh = prop::GetStaticMesh(swinger);
    if (!mesh || !R::IsLive(mesh)) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(mesh) + profile::off::USceneComponent_RelativeRotation,
                sizeof(out));
    return true;
}

bool CallOpen(void* swinger, bool damage) {
    void* const fn = VerbFor(swinger, L"Open");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"Damage", damage);
    return Call(swinger, f);
}

bool CallClose(void* swinger) {
    void* const fn = VerbFor(swinger, L"Close");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    return Call(swinger, f);
}

}  // namespace ue_wrap::swinger
