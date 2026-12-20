// ue_wrap/actors/krampus.cpp -- see ue_wrap/actors/krampus.h.

#include "ue_wrap/actors/krampus.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::krampus {
namespace {

namespace P = profile;
namespace R = reflection;

bool g_failSaid = false;

void* LiveAt(void* base, size_t off) {
    void* const v = base ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

bool Failed(const char* step) {
    if (!g_failSaid) {
        g_failSaid = true;
        UE_LOGW("krampus: the mirror's BeginPlay presentation did not run its %s -- said once", step);
    }
    return false;
}

}  // namespace

bool ApplyBeginPlayPresentation(void* krampus) {
    if (!krampus || !R::IsLive(krampus)) return false;
    static R::InstanceOffset s_lag(L"lag");
    void* const mesh = LiveAt(krampus, P::off::ACharacter_Mesh);
    const int32_t lagOff = s_lag.Of(krampus);
    void* const lag = lagOff >= 0 ? LiveAt(krampus, static_cast<size_t>(lagOff)) : nullptr;
    if (!mesh || !lag) return Failed("mesh attach (no mesh or lag)");
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_AttachToComponent"));
    if (!f.valid() || !f.Set<void*>(L"Parent", lag) || !f.Set<uint8_t>(L"LocationRule", 0) ||
        !f.Set<uint8_t>(L"RotationRule", 0) || !f.Set<uint8_t>(L"ScaleRule", 0) || !f.Set<bool>(L"bWeldSimulatedBodies", true) ||
        !Call(mesh, f))
        return Failed("mesh attach");
    if (!votv_lib::AddHint(L"Krampus is here", 1, krampus)) return Failed("hint");
    return true;
}

}  // namespace ue_wrap::krampus
