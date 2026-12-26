// ue_wrap/core/component_calls.cpp -- see component_calls.h. A function the component's own class declares keeps a
// lazy cache; one a parent declares resolves through the dispatch cache, which climbs to it.

#include "ue_wrap/core/component_calls.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"

namespace ue_wrap::component_calls {
namespace {

namespace R = ue_wrap::reflection;

void* g_setTextFn = nullptr;             // UTextBlock::SetText(FText)
const wchar_t* g_setTextParam = nullptr;
void* g_setSoundFn = nullptr;            // UAudioComponent::SetSound(USoundBase*)

}  // namespace

bool SetText(void* textBlock, const wchar_t* text) {
    if (!textBlock || !text) return false;
    if (!g_setTextFn) {
        if (void* cls = R::ClassOf(textBlock))
            g_setTextFn = R::FindFunction(cls, L"SetText");
        // One spelling answers for both: the param lookup compares insensitively, and what is
        // being tested here is whether the parameter EXISTS at all.
        if (g_setTextFn && R::FindParamOffset(g_setTextFn, L"InText") >= 0)
            g_setTextParam = L"InText";
    }
    if (!g_setTextFn || !g_setTextParam) return false;
    uint8_t ftext[ue_wrap::ftext_utils::kFTextSize];
    if (!ue_wrap::ftext_utils::MintFText(text, ftext)) return false;
    ue_wrap::ParamFrame f(g_setTextFn);
    if (!f.valid() || !f.SetRaw(g_setTextParam, ftext, sizeof(ftext))) return false;
    return ue_wrap::Call(textBlock, f);
}

bool SetSound(void* comp, void* sound) {
    if (!comp || !sound) return false;
    if (!g_setSoundFn) {
        if (void* cls = R::ClassOf(comp))
            g_setSoundFn = R::FindFunction(cls, L"SetSound");
    }
    if (!g_setSoundFn) return false;
    ue_wrap::ParamFrame f(g_setSoundFn);
    if (!f.valid() || !f.SetRaw(L"NewSound", &sound, sizeof(sound))) return false;
    return ue_wrap::Call(comp, f);
}

bool Activate(void* comp, bool reset) {
    // Declared on UActorComponent, which no component class a caller holds is.
    void* fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"Activate") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"bReset", reset);
    return ue_wrap::Call(comp, f);
}

bool SetActive(void* comp, bool value, bool reset) {
    void* fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetActive") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"bNewActive", value);
    f.Set<bool>(L"bReset", reset);
    return ue_wrap::Call(comp, f);
}

bool IsActive(void* comp, bool& active) {
    active = false;
    if (!comp) return false;
    // Game thread only: the latches below are plain statics.
    static int32_t sOff = -1;
    static uint8_t sMask = 0;
    static bool sSaid = false;
    if (sOff < 0) {
        void* const cls = R::FindClass(L"ActorComponent");
        if (!cls || !R::FindBoolProperty(cls, L"bIsActive", sOff, sMask)) {
            sOff = -1;
            if (!sSaid) {
                sSaid = true;
                UE_LOGW("component_calls: UActorComponent::bIsActive did not resolve -- every component activity read is "
                        "unavailable (retried on each read, said once)");
            }
            return false;
        }
    }
    active = (*(static_cast<const uint8_t*>(comp) + sOff) & sMask) != 0;
    return true;
}

bool SetVolumeMultiplier(void* comp, float mult) {
    if (!comp) return false;
    static void* sFn = nullptr;
    if (!sFn) {
        if (void* cls = R::ClassOf(comp))
            sFn = R::FindFunction(cls, L"SetVolumeMultiplier");
    }
    if (!sFn) return false;
    ue_wrap::ParamFrame f(sFn);
    if (!f.valid()) return false;
    f.Set<float>(L"NewVolumeMultiplier", mult);
    return ue_wrap::Call(comp, f);
}

bool SetPitchMultiplier(void* comp, float mult) {
    if (!comp) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPitchMultiplier");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<float>(L"NewPitchMultiplier", mult);
    return ue_wrap::Call(comp, f);
}

bool ReadPitchMultiplier(void* comp, float& out) {
    if (!comp || !R::IsLive(comp)) return false;
    static R::InstanceOffset sPitch(L"PitchMultiplier");
    const int32_t at = sPitch.Of(comp);
    if (at < 0) return false;
    out = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(comp) + at);
    return true;
}

bool SetWorldScale3D(void* comp, float uniformScale) {
    // Declared on USceneComponent, which no component class a caller holds is.
    void* fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetWorldScale3D") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<ue_wrap::FVector>(L"NewScale", ue_wrap::FVector{uniformScale, uniformScale, uniformScale}) &&
           ue_wrap::Call(comp, f);
}

bool SetFloatParameter(void* comp, const wchar_t* name, float value) {
    void* const fn = (comp && name) ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetFloatParameter") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<R::FName>(L"ParameterName", ue_wrap::fname_utils::StringToFName(name));
    f.Set<float>(L"Param", value);
    return ue_wrap::Call(comp, f);
}

bool ReadFloatParameter(void* comp, const wchar_t* name, float& out) {
    if (!comp || !name || !R::IsLive(comp)) return false;
    static R::InstanceOffset sParams(L"InstanceParameters");
    const int32_t at = sParams.Of(comp);
    if (at < 0) return false;
    // FParticleSysParam is a native struct: one layout for the process, resolved at the first read.
    static int32_t sStride = 0, sNameOff = -1, sScalarOff = -1;
    if (sStride <= 0) {
        void* const element = R::PropertyArrayInnerStruct(R::ClassOf(comp), L"InstanceParameters");
        if (!element) return false;
        sNameOff = R::FindPropertyOffset(element, L"Name");
        sScalarOff = R::FindPropertyOffset(element, L"Scalar");
        if (sNameOff < 0 || sScalarOff < 0) return false;
        sStride = R::StructSize(element);
        if (sStride <= 0) return false;
    }
    struct Array {
        const uint8_t* data;
        int32_t num;
        int32_t max;
    };
    const Array& params = *reinterpret_cast<const Array*>(static_cast<const uint8_t*>(comp) + at);
    if (!params.data || params.num <= 0 || params.num > 64) return false;
    const R::FName wanted = ue_wrap::fname_utils::StringToFName(name);
    for (int32_t i = 0; i < params.num; ++i) {
        const uint8_t* const element = params.data + static_cast<size_t>(i) * sStride;
        const R::FName& have = *reinterpret_cast<const R::FName*>(element + sNameOff);
        if (have.ComparisonIndex != wanted.ComparisonIndex || have.Number != wanted.Number) continue;
        out = *reinterpret_cast<const float*>(element + sScalarOff);
        return true;
    }
    return false;
}

bool CallParamless(void* obj, void* fn) {
    if (!obj || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(obj, f);
}

bool CallParamlessNamed(void* obj, const wchar_t* verb) {
    if (!obj || !verb) return false;
    return CallParamless(obj, R::FindDispatchFunctionCached(R::ClassOf(obj), verb));
}

}  // namespace ue_wrap::component_calls
