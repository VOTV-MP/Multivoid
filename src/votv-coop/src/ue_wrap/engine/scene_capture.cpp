// ue_wrap/engine/scene_capture.cpp -- see ue_wrap/engine/scene_capture.h.

#include "ue_wrap/engine/scene_capture.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/png_codec.h"

#include <cmath>
#include <initializer_list>
#include <utility>

namespace ue_wrap::scene_capture {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// ETextureRenderTargetFormat::RTF_RGBA8 and ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList (Engine_enums.hpp).
constexpr uint8_t kFormatRgba8 = 2;
constexpr uint8_t kRenderModeShowOnlyList = 2;
constexpr uint8_t kImageFormatPng = 1;   // ELowEntryImageFormat::PNG (LowEntryExtendedStandardLibrary_enums.hpp:53)

struct TArrayRaw {
    uint8_t* data;
    int32_t num;
    int32_t max;
};
// FEngineShowFlagsSetting: {FString ShowFlagName at 0, bool Enabled at 0x10}, 0x18 bytes (Engine.hpp:2230).
constexpr uint8_t kAutoExposureManual = 2;   // EAutoExposureMethod::AEM_Manual (Engine_enums.hpp:353)
constexpr int32_t kShowFlagSize = 0x18;
constexpr int32_t kShowFlagEnabled = 0x10;

// What one resolution of the engine's members found. Resolved once, on the first Create; a refusal is final for the process
// and said once.
struct Members {
    bool tried = false;
    bool ok = false;
    void* krlCdo = nullptr;
    void* fnCreate = nullptr;
    void* fnRelease = nullptr;
    void* leCdo = nullptr;       // LowEntryExtendedStandardLibrary's default object, the readback's owner
    void* fnToBytes = nullptr;   // TextureRenderTarget2DToBytes
    void* actorClass = nullptr;
    void* componentClass = nullptr;
    void* fnCapture = nullptr;
    int32_t offComponent = -1;   // ASceneCapture2D::CaptureComponent2D
    int32_t offFov = -1;         // USceneCaptureComponent2D::FOVAngle
    int32_t offMode = -1;        // USceneCaptureComponent::PrimitiveRenderMode
    int32_t offSource = -1;      // USceneCaptureComponent::CaptureSource
    int32_t offShowOnly = -1;    // USceneCaptureComponent::ShowOnlyActors
    int32_t offShowFlags = -1;   // USceneCaptureComponent::ShowFlagSettings
    int32_t offEveryFrame = -1;
    uint8_t maskEveryFrame = 0;
    int32_t offOnMovement = -1;
    uint8_t maskOnMovement = 0;
    int32_t offPostProcess = -1;       // USceneCaptureComponent2D::PostProcessSettings (an FPostProcessSettings)
    int32_t offExposureMethod = -1;    // FPostProcessSettings::AutoExposureMethod, within the struct
    int32_t offExposureOverride = -1;  // FPostProcessSettings::bOverride_AutoExposureMethod, byte within the struct
    uint8_t maskExposureOverride = 0;
};
Members g_m;

bool HasParams(void* fn, std::initializer_list<const wchar_t*> names) {
    for (const wchar_t* n : names)
        if (R::FindParamOffset(fn, n) < 0) return false;
    return true;
}

// A property of the expected type, found by name on `cls`; false, said, when it is not there or is of another type.
bool Prop(void* cls, const wchar_t* name, std::initializer_list<const wchar_t*> types, int32_t& off) {
    std::wstring type;
    if (!R::PropertyOffsetAndClass(cls, name, off, type) || off < 0) {
        UE_LOGW("scene_capture: property %ls not found", name);
        return false;
    }
    for (const wchar_t* t : types)
        if (type == t) return true;
    UE_LOGW("scene_capture: property %ls is a %ls, not the type this build of the wrapper expects", name, type.c_str());
    return false;
}

bool BoolProp(void* cls, const wchar_t* name, int32_t& off, uint8_t& mask) {
    if (R::FindBoolProperty(cls, name, off, mask) && off >= 0 && mask != 0) return true;
    UE_LOGW("scene_capture: bool property %ls not found", name);
    return false;
}

bool Resolve() {
    if (g_m.tried) return g_m.ok;
    g_m.tried = true;
    void* const krl = R::FindClass(L"KismetRenderingLibrary");
    g_m.krlCdo = R::FindClassDefaultObject(L"KismetRenderingLibrary");
    g_m.actorClass = R::FindClass(L"SceneCapture2D");
    g_m.componentClass = R::FindClass(L"SceneCaptureComponent2D");
    if (!krl || !g_m.krlCdo || !g_m.actorClass || !g_m.componentClass) {
        UE_LOGW("scene_capture: classes missing (krl=%p cdo=%p actor=%p component=%p)", krl, g_m.krlCdo, g_m.actorClass,
                g_m.componentClass);
        return false;
    }
    g_m.fnCreate = R::FindFunction(krl, L"CreateRenderTarget2D");
    g_m.fnRelease = R::FindFunction(krl, L"ReleaseRenderTarget2D");
    g_m.fnCapture = R::FindFunction(g_m.componentClass, L"CaptureScene");
    void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
    g_m.leCdo = le ? R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary") : nullptr;
    g_m.fnToBytes = le ? R::FindFunction(le, L"TextureRenderTarget2DToBytes") : nullptr;
    if (!g_m.fnCreate || !g_m.fnRelease || !g_m.fnCapture || !g_m.leCdo || !g_m.fnToBytes) {
        UE_LOGW("scene_capture: functions missing (create=%p release=%p capture=%p readback=%p)", g_m.fnCreate, g_m.fnRelease,
                g_m.fnCapture, g_m.fnToBytes);
        return false;
    }
    if (!HasParams(g_m.fnCreate, {L"WorldContextObject", L"Width", L"Height", L"Format", L"ClearColor", L"bAutoGenerateMipMaps",
                                  L"ReturnValue"}) ||
        !HasParams(g_m.fnRelease, {L"TextureRenderTarget"}) ||
        !HasParams(g_m.fnToBytes, {L"TextureRenderTarget2D", L"ImageFormat", L"ByteArray", L"CompressionQuality"})) {
        UE_LOGW("scene_capture: a render function's parameters are not what the wrapper expects");
        return false;
    }
    if (!Prop(g_m.actorClass, L"CaptureComponent2D", {L"ObjectProperty"}, g_m.offComponent) ||
        !Prop(g_m.componentClass, L"FOVAngle", {L"FloatProperty"}, g_m.offFov) ||
        !Prop(g_m.componentClass, L"PrimitiveRenderMode", {L"ByteProperty", L"EnumProperty"}, g_m.offMode) ||
        !Prop(g_m.componentClass, L"CaptureSource", {L"ByteProperty", L"EnumProperty"}, g_m.offSource) ||
        !Prop(g_m.componentClass, L"ShowOnlyActors", {L"ArrayProperty"}, g_m.offShowOnly) ||
        !Prop(g_m.componentClass, L"ShowFlagSettings", {L"ArrayProperty"}, g_m.offShowFlags) ||
        !BoolProp(g_m.componentClass, L"bCaptureEveryFrame", g_m.offEveryFrame, g_m.maskEveryFrame) ||
        !BoolProp(g_m.componentClass, L"bCaptureOnMovement", g_m.offOnMovement, g_m.maskOnMovement) ||
        !Prop(g_m.componentClass, L"PostProcessSettings", {L"StructProperty"}, g_m.offPostProcess))
        return false;
    void* const pps = R::PropertyInnerStruct(g_m.componentClass, L"PostProcessSettings");
    if (!pps || !Prop(pps, L"AutoExposureMethod", {L"ByteProperty"}, g_m.offExposureMethod) ||
        !BoolProp(pps, L"bOverride_AutoExposureMethod", g_m.offExposureOverride, g_m.maskExposureOverride))
        return false;
    g_m.ok = true;
    return true;
}

// The component's ShowFlagSettings made exactly `names`, each turned off. The element's size is read from the engine, and a build
// whose struct is not the one this writes is refused.
bool WriteShowFlags(void* comp, const std::vector<std::wstring>& names) {
    void* const elem = R::PropertyArrayInnerStruct(g_m.componentClass, L"ShowFlagSettings");
    if (!elem || R::StructSize(elem) != kShowFlagSize) {
        UE_LOGW("scene_capture: ShowFlagSettings elements are %d bytes, not %d", elem ? R::StructSize(elem) : -1, kShowFlagSize);
        return false;
    }
    std::vector<uint8_t> entries(names.size() * static_cast<size_t>(kShowFlagSize), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        uint8_t* const e = entries.data() + i * static_cast<size_t>(kShowFlagSize);
        if (!fstring_utils::MintFString(names[i], e)) return false;
        e[kShowFlagEnabled] = 0;
    }
    return save_record::ReplaceArray(comp, g_m.offShowFlags, entries.data(), static_cast<int32_t>(names.size()), kShowFlagSize);
}

// The component's own exposure method: manual and overridden, or left to the engine.
void WriteExposure(void* comp, bool manual) {
    auto* const pps = static_cast<uint8_t*>(comp) + g_m.offPostProcess;
    if (manual) {
        pps[g_m.offExposureMethod] = kAutoExposureManual;
        pps[g_m.offExposureOverride] = static_cast<uint8_t>(pps[g_m.offExposureOverride] | g_m.maskExposureOverride);
    } else {
        pps[g_m.offExposureOverride] = static_cast<uint8_t>(pps[g_m.offExposureOverride] & ~g_m.maskExposureOverride);
    }
}

// The properties of the capture component that make it a one-shot rig, and the picture's own settings; runs on the deferred
// actor, after its components exist and before FinishSpawning registers them.
struct Setup {
    void* target;
    float fovDeg;
    const Config* config;
    bool ok;
};

void Configure(void* ctx, void* actor) {
    auto* s = static_cast<Setup*>(ctx);
    void* const comp = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + g_m.offComponent);
    if (!comp || !R::IsLive(comp)) {
        UE_LOGW("scene_capture: the spawned actor has no capture component");
        return;
    }
    auto* const bytes = static_cast<uint8_t*>(comp);
    bytes[g_m.offEveryFrame] = static_cast<uint8_t>(bytes[g_m.offEveryFrame] & ~g_m.maskEveryFrame);
    bytes[g_m.offOnMovement] = static_cast<uint8_t>(bytes[g_m.offOnMovement] & ~g_m.maskOnMovement);
    *reinterpret_cast<float*>(bytes + g_m.offFov) = s->fovDeg;
    bytes[g_m.offMode] = kRenderModeShowOnlyList;
    bytes[g_m.offSource] = static_cast<uint8_t>(s->config->source);
    WriteExposure(comp, s->config->manualExposure);
    s->ok = field_io::WriteObjectProperty(comp, L"TextureTarget", s->target) && WriteShowFlags(comp, s->config->flagsOff);
}

void ReleaseTarget(void* target) {
    ParamFrame f(g_m.fnRelease);
    if (!f.valid() || !f.Set(L"TextureRenderTarget", target) || !Call(g_m.krlCdo, f))
        UE_LOGW("scene_capture: ReleaseRenderTarget2D failed; the render target is left to the engine's collector");
}

}  // namespace

bool Rig::Create(int width, int height, float fovDeg, const FLinearColor& clear, const Config& config) {
    Destroy();
    if (!Resolve()) return false;
    void* const world = E::GetWorldContext();
    if (!world || width <= 0 || height <= 0) {
        UE_LOGW("scene_capture: no world context or a bad size %dx%d", width, height);
        return false;
    }
    void* target = nullptr;
    {
        ParamFrame f(g_m.fnCreate);
        const int32_t w = width, h = height;
        const bool noMips = false;
        if (!f.valid() || !f.Set(L"WorldContextObject", world) || !f.Set(L"Width", w) || !f.Set(L"Height", h) ||
            !f.Set(L"Format", kFormatRgba8) || !f.Set(L"ClearColor", clear) || !f.Set(L"bAutoGenerateMipMaps", noMips) ||
            !Call(g_m.krlCdo, f)) {
            UE_LOGW("scene_capture: CreateRenderTarget2D call failed");
            return false;
        }
        target = f.Get<void*>(L"ReturnValue");
    }
    if (!target || !R::IsLive(target)) {
        UE_LOGW("scene_capture: CreateRenderTarget2D returned null");
        return false;
    }
    Setup setup{target, fovDeg, &config, false};
    void* const actor = E::SpawnActor(g_m.actorClass, FVector{0.f, 0.f, 0.f}, false, &Configure, &setup);
    void* const comp = actor ? *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + g_m.offComponent) : nullptr;
    if (!actor || !comp || !setup.ok) {
        UE_LOGW("scene_capture: the capture actor was not made (actor=%p component=%p configured=%d)", actor, comp,
                setup.ok ? 1 : 0);
        if (actor) E::DestroyActor(actor);
        ReleaseTarget(target);
        return false;
    }
    actor_.Set(actor);
    component_.Set(comp);
    target_.Set(target);
    width_ = width;
    height_ = height;
    return true;
}

bool Rig::Aim(void* subject, const FVector& location, const FRotator& rotation) {
    void* const actor = actor_.Get();
    void* const comp = component_.Get();
    if (!actor || !comp || !subject) return false;
    if (!E::SetActorLocation(actor, location) || !E::SetActorRotation(actor, rotation)) return false;
    // The list holds the subject alone: another actor left over from an earlier aim is taken out.
    int32_t num = 0;
    const int32_t at = field_io::FindInArrayField(comp, g_m.offShowOnly, &subject, sizeof(subject), &num);
    if (at == 0 && num == 1) return true;
    while (field_io::ArrayPropertyNum(comp, L"ShowOnlyActors") > 0)
        if (!field_io::RemoveAtArrayField(comp, g_m.offShowOnly, 0, sizeof(subject))) return false;
    return field_io::AppendToArrayField(comp, g_m.offShowOnly, &subject, sizeof(subject));
}

bool Rig::Shoot() {
    void* const comp = component_.Get();
    if (!comp) return false;
    ParamFrame f(g_m.fnCapture);
    return f.valid() && Call(comp, f);
}

bool Rig::ReadBgra(std::vector<uint8_t>& out) {
    void* const target = target_.Get();
    if (!target) return false;
    ParamFrame f(g_m.fnToBytes);
    if (!f.valid() || !f.Set(L"TextureRenderTarget2D", target) || !f.Set(L"ImageFormat", kImageFormatPng) ||
        !f.Set(L"CompressionQuality", int32_t{1}) || !Call(g_m.leCdo, f)) {
        UE_LOGW("scene_capture: the render target's readback call failed");
        return false;
    }
    const TArrayRaw bytes = f.Get<TArrayRaw>(L"ByteArray");
    if (!bytes.data) {
        UE_LOGW("scene_capture: the render target's readback returned no bytes");
        return false;
    }
    int w = 0, h = 0;
    std::vector<uint8_t> pixels;
    const bool decoded = bytes.num > 0 && png_codec::DecodeBgra(bytes.data, static_cast<size_t>(bytes.num), w, h, pixels);
    R::EngineFree(bytes.data);
    if (!decoded || w != width_ || h != height_) {
        UE_LOGW("scene_capture: the readback is %s (%dx%d, wanted %dx%d)", decoded ? "another size" : "not a decodable image", w, h,
                width_, height_);
        return false;
    }
    out = std::move(pixels);
    return true;
}

void Rig::Destroy() {
    void* const actor = actor_.Get();
    void* const target = target_.Get();
    component_.Reset();
    actor_.Reset();
    target_.Reset();
    width_ = height_ = 0;
    if (actor) E::DestroyActor(actor);
    if (target && g_m.ok) ReleaseTarget(target);
}

bool FrameTop(void* subject, void* mesh, float aimBelowTop, float viewFraction, float fovDeg, Framing& out) {
    constexpr float kPi = 3.14159265358979f;
    FVector at{}, origin{}, extent{};
    FRotator rot{};
    if (!subject || !mesh || !E::TryGetActorLocation(subject, at) || !E::TryGetActorRotation(subject, rot) ||
        !E::TryGetComponentBounds(mesh, origin, extent) || extent.Z <= 0.f) {
        UE_LOGW("scene_capture: the subject's place or its mesh's bounds could not be read");
        return false;
    }
    const float height = extent.Z * 2.f;
    const float aimZ = origin.Z + extent.Z - height * aimBelowTop;
    const float dist = height * viewFraction * 0.5f / std::tan(fovDeg * kPi / 360.f);
    const float yaw = rot.Yaw * kPi / 180.f;
    out.location = FVector{at.X + std::cos(yaw) * dist, at.Y + std::sin(yaw) * dist, aimZ};
    out.rotation = FRotator{0.f, rot.Yaw + 180.f, 0.f};
    out.boxHeight = height;
    out.distance = dist;
    return true;
}

Config BaseConfig() {
    Config c;
    c.source = Source::BaseColor;
    return c;
}

Config UnlitConfig() {
    Config c;
    c.source = Source::FinalColorLDR;
    c.flagsOff = {L"Lighting"};
    c.manualExposure = true;
    return c;
}

bool Shoot2(Rig& base, Rig& unlit, std::vector<uint8_t>& outBgra) {
    if (!base.valid() || !unlit.valid() || base.width() != unlit.width() || base.height() != unlit.height()) {
        UE_LOGW("scene_capture: Shoot2 wants two valid rigs of one size (%dx%d and %dx%d)", base.width(), base.height(),
                unlit.width(), unlit.height());
        return false;
    }
    std::vector<uint8_t> a, b;
    if (!base.Shoot() || !unlit.Shoot() || !base.ReadBgra(a) || !unlit.ReadBgra(b) || a.size() != b.size()) return false;
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
        for (size_t c = 0; c < 3; ++c) a[i + c] = a[i + c] > b[i + c] ? a[i + c] : b[i + c];
        a[i + 3] = 255;
    }
    outBgra = std::move(a);
    return true;
}

}  // namespace ue_wrap::scene_capture
