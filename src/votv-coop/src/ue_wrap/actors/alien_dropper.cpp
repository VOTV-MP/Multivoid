// ue_wrap/actors/alien_dropper.cpp -- see ue_wrap/actors/alien_dropper.h.

#include "ue_wrap/actors/alien_dropper.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace ue_wrap::alien_dropper {
namespace {

namespace R = ue_wrap::reflection;

constexpr const wchar_t* kClass = L"ufoAlienDropper_C";
constexpr float kHealSeconds = 0.1f;   // ReceiveBeginPlay's own K2_SetTimerDelegate on `healer`
R::BoolOffset g_arrived{L"arrived"};
R::InstanceOffset g_direction{L"Timeline_0__Direction_599A2DDE480D6BBCAD843EA25BEE5176"};
R::InstanceOffset g_timeline{L"Timeline_0"};
R::InstanceOffset g_effect{L"eff_halloweenPower"};
R::InstanceOffset g_saucer{L"grayufoSK"};

void* ReadObject(void* obj, R::InstanceOffset& prop) {
    const int32_t off = obj ? prop.Of(obj) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

// K2_AttachToComponent as the graph calls it: every rule KeepRelative, no socket, welded.
bool AttachKeepRelative(void* component, void* parent) {
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(component), L"K2_AttachToComponent"));
    return f.valid() && f.Set<void*>(L"Parent", parent) && f.Set<uint8_t>(L"LocationRule", 0) &&
           f.Set<uint8_t>(L"RotationRule", 0) && f.Set<uint8_t>(L"ScaleRule", 0) &&
           f.Set<uint8_t>(L"bWeldSimulatedBodies", 1) && Call(component, f);
}

}  // namespace

std::vector<void*> Droppers() {
    std::vector<void*> out;
    object_index::DrainAll();
    if (void* const cls = object_index::ClassByName(kClass))
        object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &out);
    std::erase_if(out, [](void* o) { return !o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__"); });
    return out;
}

bool IsDropper(void* actor) {
    void* cls = actor && R::IsLive(actor) ? object_index::ClassByName(kClass) : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1);
}

bool Arrived(void* dropper) {
    int32_t off = -1;
    uint8_t mask = 0;
    return dropper && g_arrived.Of(dropper, off, mask) && (static_cast<const uint8_t*>(dropper)[off] & mask) != 0;
}

bool Rising(void* dropper) {
    const int32_t off = dropper ? g_direction.Of(dropper) : -1;
    return off >= 0 && static_cast<const uint8_t*>(dropper)[off] == 1;   // ETimelineDirection::Backward
}

bool Powered(void* dropper) {
    bool on = false;
    return component_calls::IsActive(ReadObject(dropper, g_effect), on) && on;
}

float SaucerOffset(void* dropper) {
    void* const saucer = ReadObject(dropper, g_saucer);
    if (!saucer) return 0.f;
    const FVector at = engine::GetComponentRelativeLocation(saucer);
    return std::sqrt(at.X * at.X + at.Y * at.Y + at.Z * at.Z);
}

bool Descend(void* dropper) { return component_calls::CallParamlessNamed(dropper, L"forceDeploy"); }

bool Rise(void* dropper) {
    if (void* const effect = ReadObject(dropper, g_effect)) component_calls::CallParamlessNamed(effect, L"Deactivate");
    void* const timeline = ReadObject(dropper, g_timeline);
    return timeline && component_calls::CallParamlessNamed(timeline, L"ReverseFromEnd");
}

bool GivePower(void* dropper, void* body) {
    void* const effect = ReadObject(dropper, g_effect);
    void* const root = body ? engine::RootComponentOf(body) : nullptr;
    const bool shown = effect && root && component_calls::Activate(effect, false) && AttachKeepRelative(effect, root);
    return kismet_timer::Arm(dropper, L"healer", kHealSeconds, true) && shown;
}

}  // namespace ue_wrap::alien_dropper
