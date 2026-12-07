// ue_wrap/actors/generator_portable.cpp -- see ue_wrap/actors/generator_portable.h.

#include "ue_wrap/actors/generator_portable.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>

namespace ue_wrap::generator_portable {
namespace {

namespace R = reflection;

// The class as this world holds it, and its layout, read off the class object it was found on and asked again for another.
struct Layout {
    CachedObjRef cls;
    int32_t fuelOff = -1;
    int32_t activeOff = -1;
    uint8_t activeMask = 0;
    int32_t useOff = -1;
    bool ok = false;
    bool warned = false;
};
Layout g_layout;

void* GeneratorClass() {
    if (void* c = g_layout.cls.Get()) return c;
    void* c = object_index::ClassByName(L"prop_generatorP_C");
    if (!c) return nullptr;
    g_layout = Layout{};
    g_layout.cls.Set(c);
    return c;
}

bool EnsureLayout() {
    void* cls = GeneratorClass();
    if (!cls) return false;
    if (g_layout.ok) return true;
    g_layout.fuelOff = R::FindPropertyOffset(cls, L"fuel");
    g_layout.useOff = R::FindPropertyOffset(cls, L"use");
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(cls, L"isActive", off, mask) && off >= 0 && mask != 0) {
        g_layout.activeOff = off;
        g_layout.activeMask = mask;
    }
    g_layout.ok = g_layout.fuelOff >= 0 && g_layout.activeOff >= 0 && g_layout.useOff >= 0;
    if (!g_layout.ok && !g_layout.warned) {
        g_layout.warned = true;
        UE_LOGE("generator_portable: prop_generatorP_C did not resolve `fuel`, `isActive` or `use` (%d, %d, %d)",
                g_layout.fuelOff, g_layout.activeOff, g_layout.useOff);
    }
    return g_layout.ok;
}

void* UseComponent(void* generator) {
    if (!IsGenerator(generator) || !R::IsLive(generator) || !EnsureLayout()) return nullptr;
    void* use = nullptr;
    std::memcpy(&use, static_cast<const uint8_t*>(generator) + g_layout.useOff, sizeof(use));
    return use && R::IsLive(use) ? use : nullptr;
}

}  // namespace

bool IsGenerator(void* obj) {
    void* base = obj ? GeneratorClass() : nullptr;
    void* cls = base ? R::ClassOf(obj) : nullptr;
    return cls && (cls == base || R::IsDescendantOfAny(cls, &base, 1));
}

size_t ForEachGenerator(void (*fn)(void* ctx, void* generator), void* ctx) {
    void* cls = fn ? GeneratorClass() : nullptr;
    if (!cls) return 0;
    struct Thunk {
        void (*fn)(void*, void*);
        void* ctx;
    } thunk{fn, ctx};
    return object_index::ForEachInstance(cls, [](void* t, void* obj, int32_t) {
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        const Thunk& th = *static_cast<const Thunk*>(t);
        th.fn(th.ctx, obj);
    }, &thunk);
}

std::wstring KeyOf(void* generator) {
    if (!IsGenerator(generator) || !R::IsLive(generator)) return {};
    std::wstring key = prop::GetInteractableKeyString(generator);
    return key == L"None" ? std::wstring() : key;
}

bool Read(void* generator, float& fuel, bool& active) {
    if (!IsGenerator(generator) || !R::IsLive(generator) || !EnsureLayout()) return false;
    const uint8_t* b = static_cast<const uint8_t*>(generator);
    float f = 0.f;
    std::memcpy(&f, b + g_layout.fuelOff, sizeof(f));
    if (!std::isfinite(f)) return false;
    fuel = f;
    active = (b[g_layout.activeOff] & g_layout.activeMask) != 0;
    return true;
}

bool WriteFuel(void* generator, float fuel) {
    if (!IsGenerator(generator) || !R::IsLive(generator) || !EnsureLayout()) return false;
    std::memcpy(static_cast<uint8_t*>(generator) + g_layout.fuelOff, &fuel, sizeof(fuel));
    return true;
}

bool WriteActive(void* generator, bool active) {
    if (!IsGenerator(generator) || !R::IsLive(generator) || !EnsureLayout()) return false;
    uint8_t& b = static_cast<uint8_t*>(generator)[g_layout.activeOff];
    b = active ? static_cast<uint8_t>(b | g_layout.activeMask) : static_cast<uint8_t>(b & ~g_layout.activeMask);
    return true;
}

bool CallTryActivate(void* generator) {
    return IsGenerator(generator) && R::IsLive(generator) && component_calls::CallParamlessNamed(generator, L"tryActivate");
}

bool CallActivateOutlets(void* generator) {
    return IsGenerator(generator) && R::IsLive(generator) &&
           component_calls::CallParamlessNamed(generator, L"activateOutlets");
}

bool CallPress(void* generator, void* player) {
    void* use = UseComponent(generator);
    FVector at{};
    return use && player && engine::TryGetActorLocation(generator, at) &&
           prop_use::CallActionOptionIndex(generator, player, use, at, kStartAction, use);
}

}  // namespace ue_wrap::generator_portable
