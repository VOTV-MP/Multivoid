// ue_wrap/engine/scene_capture.cpp -- see ue_wrap/engine/scene_capture.h.

#include "ue_wrap/engine/scene_capture.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/png_codec.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace ue_wrap::scene_capture {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// ETextureRenderTargetFormat::RTF_RGBA8 and ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList (Engine_enums.hpp).
constexpr uint8_t kFormatRgba8 = 2;
constexpr uint8_t kFormatRgba8Srgb = 3;   // RTF_RGBA8_SRGB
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
    g_m.fnCapture = R::FindFunction(g_m.componentClass, L"CaptureScene");
    void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
    g_m.leCdo = le ? R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary") : nullptr;
    g_m.fnToBytes = le ? R::FindFunction(le, L"TextureRenderTarget2DToBytes") : nullptr;
    if (!g_m.fnCreate || !g_m.fnCapture || !g_m.leCdo || !g_m.fnToBytes) {
        UE_LOGW("scene_capture: functions missing (create=%p capture=%p readback=%p)", g_m.fnCreate, g_m.fnCapture,
                g_m.fnToBytes);
        return false;
    }
    if (!HasParams(g_m.fnCreate, {L"WorldContextObject", L"Width", L"Height", L"Format", L"ClearColor", L"bAutoGenerateMipMaps",
                                  L"ReturnValue"}) ||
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
    if (!whiteboard_draw::ReleaseTarget(target))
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
            !f.Set(L"Format", config.srgbTarget ? kFormatRgba8Srgb : kFormatRgba8) || !f.Set(L"ClearColor", clear) || !f.Set(L"bAutoGenerateMipMaps", noMips) ||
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

namespace {

// Nothing drawn is the far plane, whose encoded depth is 0 in each channel.
bool Drawn(const std::vector<uint8_t>& depth, size_t pixel) {
    return depth[pixel * 4] || depth[pixel * 4 + 1] || depth[pixel * 4 + 2];
}

// How far what is drawn above the middle of a square depth picture reaches from that middle, up and to a side, in pixels.
void ReachAbove(const std::vector<uint8_t>& depth, int pixels, int& up, int& side) {
    up = side = 0;
    const int mid = pixels / 2;
    for (int y = 0; y < mid; ++y)
        for (int x = 0; x < pixels; ++x) {
            if (!Drawn(depth, static_cast<size_t>(y) * static_cast<size_t>(pixels) + static_cast<size_t>(x))) continue;
            up = (std::max)(up, mid - y);
            side = (std::max)(side, x < mid ? mid - x : x - mid + 1);
        }
}

// The box of what is drawn in a depth picture, in pixels from its top left, its last column and row included; false when
// nothing is.
bool DrawnBox(const std::vector<uint8_t>& depth, int width, int height, int& left, int& top, int& right, int& bottom) {
    left = width;
    top = height;
    right = bottom = -1;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            if (!Drawn(depth, static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x))) continue;
            left = (std::min)(left, x);
            top = (std::min)(top, y);
            right = (std::max)(right, x);
            bottom = (std::max)(bottom, y);
        }
    return right >= 0;
}

}  // namespace

const char* ShootPortrait(void* subject, void* mesh, const Framing& framing, const uint8_t (&background)[3],
                          std::vector<uint8_t>& out) {
    constexpr float kFovDeg = 30.f, kHalfFovRad = 0.261799388f, kRad = 0.01745329252f;
    FVector head{};
    FRotator facing{};
    if (!subject || !mesh || !E::TryGetActorRotation(subject, facing) || !E::GetBoneWorldLocationByName(mesh, L"head", head))
        return "the body's facing or its head bone could not be read";
    const Head* const bust = std::get_if<Head>(&framing);
    const Figure* const figure = std::get_if<Figure>(&framing);
    const int width = bust ? bust->pixels : figure->width, height = bust ? bust->pixels : figure->height;
    const FRotator back{0.f, facing.Yaw + 180.f, 0.f};

    // The albedo is linear, as the scene's buffer holds it: its target encodes it, or every picture is far too dark.
    Config albedo, glow, depth;
    albedo.source = Source::BaseColor;
    albedo.srgbTarget = true;
    glow.source = Source::FinalColorLDR;
    glow.flagsOff = {L"Lighting"};
    glow.manualExposure = true;
    depth.source = Source::DeviceDepth;
    const Config* const configs[3] = {&albedo, &glow, &depth};
    Rig rigs[3];
    std::vector<uint8_t> read[3];
    const char* why = nullptr;
    for (int i = 0; i < 3 && !why; ++i)
        if (!rigs[i].Create(width, height, kFovDeg, FLinearColor{0.f, 0.f, 0.f, 1.f}, *configs[i])) why = "a capture rig could not be made";
    // One drawing `view` cm wide (the field of view is the horizontal one), its middle `above` the head bone and `aside`
    // of it to the picture's right.
    const auto shoot = [&](int i, float view, float above, float aside) {
        const float dist = view * 0.5f / std::tan(kHalfFovRad), yaw = facing.Yaw * kRad;
        const float ahead = std::cos(yaw), across = std::sin(yaw);
        const FVector from{head.X + ahead * dist + across * aside, head.Y + across * dist - ahead * aside, head.Z + above};
        if (!rigs[i].Aim(subject, from, back)) why = "a capture rig could not be aimed";
        else if (!rigs[i].Shoot() || !rigs[i].ReadBgra(read[i])) why = "a drawing or its readback failed";
    };
    float view = 0.f, above = 0.f, aside = 0.f;
    if (bust) {
        // The frame: `viewCm` around the head bone, unless the body reaches out of it. Its reach is read off a wide depth
        // picture.
        constexpr float kWideCm = 256.f, kMarginCm = 4.f;
        float top = bust->viewCm * 0.5f;
        view = bust->viewCm;
        if (!why) shoot(2, kWideCm, 0.f, 0.f);
        if (!why) {
            int up = 0, side = 0;
            ReachAbove(read[2], width, up, side);
            const float cm = kWideCm / static_cast<float>(width);
            top = (std::max)(top, static_cast<float>(up) * cm + kMarginCm);
            view = (std::max)(bust->viewCm * 0.5f + top, 2.f * (static_cast<float>(side) * cm + kMarginCm));
        }
        above = top - view * 0.5f;
    } else {
        // The whole body: its box read off a wide depth picture whose middle lies under the head bone, so that the feet of
        // a tall body are inside it.
        constexpr float kWideCm = 384.f, kBelowHeadCm = 60.f, kMargin = 0.06f;
        if (!why) shoot(2, kWideCm, -kBelowHeadCm, 0.f);
        int left = 0, top = 0, right = 0, bottom = 0;
        if (!why && !DrawnBox(read[2], width, height, left, top, right, bottom)) why = "nothing of the body was drawn";
        if (!why) {
            const float cm = kWideCm / static_cast<float>(width);   // of a pixel, across and down alike
            const float across = static_cast<float>(right - left + 1) * cm, down = static_cast<float>(bottom - top + 1) * cm;
            view = (std::max)(across, down * static_cast<float>(width) / static_cast<float>(height)) / (1.f - 2.f * kMargin);
            aside = static_cast<float>(left + right + 1 - width) * 0.5f * cm;
            above = static_cast<float>(height - top - bottom - 1) * 0.5f * cm - kBelowHeadCm;
        }
    }
    for (int i = 0; i < 3 && !why; ++i) shoot(i, view, above, aside);
    for (Rig& rig : rigs) rig.Destroy();
    if (why) return why;

    out = std::move(read[0]);
    for (size_t i = 0; i + 3 < out.size(); i += 4) {
        const bool body = Drawn(read[2], i / 4);
        for (size_t c = 0; c < 3; ++c) out[i + c] = !body ? background[c] : out[i + c] > read[1][i + c] ? out[i + c] : read[1][i + c];
        out[i + 3] = 255;
    }
    return nullptr;
}

}  // namespace ue_wrap::scene_capture
