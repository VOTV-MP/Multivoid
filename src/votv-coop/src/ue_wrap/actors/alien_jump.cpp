// ue_wrap/actors/alien_jump.cpp -- see ue_wrap/actors/alien_jump.h.

#include "ue_wrap/actors/alien_jump.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::alien_jump {
namespace {

namespace R = reflection;

bool ReadBool(void* actor, const wchar_t* name, bool& out) {
    if (!actor || !R::IsLive(actor)) return false;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(actor), name, off, mask) || off < 0) return false;
    out = (static_cast<const uint8_t*>(actor)[off] & mask) != 0;
    return true;
}

// The component the class's own variable `name` holds, or null.
void* Component(void* actor, const wchar_t* name) {
    if (!actor || !R::IsLive(actor)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), name);
    if (off < 0) return nullptr;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(actor) + off, sizeof(component));
    return component && R::IsLive(component) ? component : nullptr;
}

}  // namespace

bool IsClass(void* actor) {
    return actor && R::IsLive(actor) && R::NameEquals(R::NameOf(R::ClassOf(actor)), L"alienJump_C");
}

bool ReadCanJump(void* actor, bool& out) { return ReadBool(actor, L"canJump", out); }

bool ReadHidden(void* actor, bool& out) { return ReadBool(actor, L"bHidden", out); }

bool ShowWithCry(void* actor) {
    if (!actor || !engine::SetActorHiddenInGame(actor, false)) return false;
    void* const audio = Component(actor, L"Audio");
    if (!audio) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(audio), L"Activate"));
    return f.valid() && f.Set<bool>(L"bReset", false) && Call(audio, f);
}

bool Hide(void* actor) { return actor && engine::SetActorHiddenInGame(actor, true); }

bool TriggerPlace(void* actor, FVector& out) {
    void* const box = Component(actor, L"Box");
    return box && engine::TryGetComponentLocation(box, out);
}

}  // namespace ue_wrap::alien_jump
