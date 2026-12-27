// ue_wrap/engine/slate_brush.cpp -- see ue_wrap/engine/slate_brush.h.

#include "ue_wrap/engine/slate_brush.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/object_spawn.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace ue_wrap::slate_brush {
namespace {

namespace R = reflection;
namespace P = profile;

// ESlateBrushDrawType::Box and ::Image, ESlateBrushImageType::FullColor.
constexpr uint8_t kDrawBox = 1;
constexpr uint8_t kDrawImage = 3;
constexpr uint8_t kImageFullColor = 1;

struct Asset {
    const wchar_t* path;
    const char*    what;
    void*          obj;
    ue_wrap::reflection::SlotId        idx;
    bool           said;
};

Asset g_assets[5] = {
    {L"/Game/textures/ui/inst_uiBackground.inst_uiBackground", "inst_uiBackground", nullptr, {}, false},
    {L"/Game/textures/ui/inst_uiBorder.inst_uiBorder",         "inst_uiBorder",     nullptr, {}, false},
    {L"/Game/textures/ui/inst_uiButton.inst_uiButton",         "inst_uiButton",     nullptr, {}, false},
    {L"/Game/audio/ui/buttonclick.buttonclick",                "buttonclick",       nullptr, {}, false},
    {L"/Game/audio/ui/buttonrollover.buttonrollover",          "buttonrollover",    nullptr, {}, false},
};

void* Load(Asset& a) {
    if (a.obj && R::IsLiveAt(a.obj, a.idx)) return a.obj;
    a.obj = ue_wrap::asset_load::LoadObjectByPath(a.path);
    a.idx = a.obj ? R::SlotOf(a.obj) : ue_wrap::reflection::SlotId{};
    if (!a.obj && !a.said) {
        a.said = true;
        UE_LOGE("native_brush: %s did not load from %ls (RyRuntime loader %s)", a.what, a.path,
                ue_wrap::asset_load::Available() ? "present, so the path or the asset is wrong" : "absent");
    }
    return a.obj;
}

// The members of the two structs, read from the live reflection once.
struct Layout {
    bool tried = false;
    bool ok = false;
    void* setBrushFn = nullptr;
    void* setStyleFn = nullptr;
    // UImage::Brush and the members of FSlateBrush.
    int32_t imageBrush = -1, brushSize = 0;
    int32_t imageSize = -1, margin = -1, tint = -1, tintColor = -1, resource = -1, resourceName = -1, drawAs = -1,
            imageType = -1;
    // FSlateBrush::UVRegion and the members of its FBox2D; -1 leaves only the cell brush unbuildable.
    int32_t uvRegion = -1, uvMin = -1, uvMax = -1, uvValid = -1;
    // UButton::WidgetStyle and the members of FButtonStyle.
    int32_t buttonStyle = -1, styleSize = 0;
    int32_t brushAt[4] = {-1, -1, -1, -1};   // Normal, Hovered, Pressed, Disabled
    int32_t normalPad = -1, pressedPad = -1, pressedSound = -1, hoveredSound = -1;
    int32_t soundSize = 0, soundResource = -1;
};
Layout g_layout;

bool Resolve() {
    Layout& l = g_layout;
    if (l.tried) return l.ok;
    void* const image = R::FindClass(L"Image");
    void* const button = R::FindClass(P::name::ButtonClass);
    if (!image || !button) return false;   // a class not listed yet is asked again
    l.tried = true;
    void* const brush = R::PropertyInnerStruct(image, L"Brush");
    void* const style = R::PropertyInnerStruct(button, L"WidgetStyle");
    void* const color = brush ? R::PropertyInnerStruct(brush, L"TintColor") : nullptr;
    void* const sound = style ? R::PropertyInnerStruct(style, L"PressedSlateSound") : nullptr;
    l.setBrushFn = R::FindFunction(image, L"SetBrush");
    l.setStyleFn = R::FindFunction(button, L"SetStyle");
    if (!brush || !style || !color || !sound || !l.setBrushFn || !l.setStyleFn) {
        UE_LOGE("native_brush: the reflected layout is incomplete (brush=%p style=%p color=%p sound=%p SetBrush=%p "
                "SetStyle=%p) -- no brush or style can be built", brush, style, color, sound, l.setBrushFn,
                l.setStyleFn);
        return false;
    }
    l.imageBrush = R::FindPropertyOffset(image, L"Brush");
    l.brushSize = R::StructSize(brush);
    l.imageSize = R::FindPropertyOffset(brush, L"ImageSize");
    l.margin = R::FindPropertyOffset(brush, L"Margin");
    l.tint = R::FindPropertyOffset(brush, L"TintColor");
    l.tintColor = R::FindPropertyOffset(color, L"SpecifiedColor");
    l.resource = R::FindPropertyOffset(brush, L"ResourceObject");
    l.resourceName = R::FindPropertyOffset(brush, L"ResourceName");
    l.drawAs = R::FindPropertyOffset(brush, L"DrawAs");
    l.imageType = R::FindPropertyOffset(brush, L"ImageType");
    l.uvRegion = R::FindPropertyOffset(brush, L"UVRegion");
    if (void* const box = R::PropertyInnerStruct(brush, L"UVRegion")) {
        l.uvMin = R::FindPropertyOffset(box, L"Min");
        l.uvMax = R::FindPropertyOffset(box, L"Max");
        l.uvValid = R::FindPropertyOffset(box, L"bIsValid");
    }
    l.buttonStyle = R::FindPropertyOffset(button, L"WidgetStyle");
    l.styleSize = R::StructSize(style);
    static const wchar_t* const kBrushNames[4] = {L"Normal", L"Hovered", L"Pressed", L"Disabled"};
    for (int i = 0; i < 4; ++i) l.brushAt[i] = R::FindPropertyOffset(style, kBrushNames[i]);
    l.normalPad = R::FindPropertyOffset(style, L"NormalPadding");
    l.pressedPad = R::FindPropertyOffset(style, L"PressedPadding");
    l.pressedSound = R::FindPropertyOffset(style, L"PressedSlateSound");
    l.hoveredSound = R::FindPropertyOffset(style, L"HoveredSlateSound");
    l.soundSize = R::StructSize(sound);
    l.soundResource = R::FindPropertyOffset(sound, L"ResourceObject");

    bool found = l.imageBrush >= 0 && l.imageSize >= 0 && l.margin >= 0 && l.tint >= 0 && l.tintColor >= 0 &&
                 l.resource >= 0 && l.drawAs >= 0 && l.buttonStyle >= 0 && l.normalPad >= 0 && l.pressedPad >= 0 &&
                 l.pressedSound >= 0 && l.hoveredSound >= 0 && l.soundResource >= 0;
    for (int i = 0; i < 4; ++i) found = found && l.brushAt[i] >= 0;
    // The two spans reflection does not list (the brush's shared-pointer handle, the sound's cache) are the profile's
    // constants, trusted only when the reflected sizes and the resource members agree with the profile's.
    const bool matches = l.brushSize == static_cast<int32_t>(P::off::FSlateBrush_Size) &&
                         l.resource == static_cast<int32_t>(P::off::FSlateBrush_ResourceObject) &&
                         l.soundSize == static_cast<int32_t>(P::off::FSlateSound_Size) &&
                         l.soundResource == 0 && l.styleSize > 0;
    if (!found || !matches) {
        UE_LOGE("native_brush: the reflected layout differs from the profile it was written against (members found=%d "
                "brush=%d/%zu resource=%d/%zu sound=%d/%zu) -- no brush or style can be built", found ? 1 : 0,
                l.brushSize, P::off::FSlateBrush_Size, l.resource, P::off::FSlateBrush_ResourceObject, l.soundSize,
                P::off::FSlateSound_Size);
        return false;
    }
    l.ok = true;
    return true;
}

// One brush, written in place in `blob` (a copy of a widget's own brush or style) at `at`.
void WriteBox(std::vector<uint8_t>& blob, int32_t at, void* material, const FLinearColor& tint, float margin) {
    const Layout& l = g_layout;
    uint8_t* b = blob.data() + at;
    // The handle is the engine's cache of the resource: a copied one would share the widget's count.
    std::memset(b + P::off::FSlateBrush_ResourceHandle, 0, P::off::FSlateBrush_HandleSize);
    std::memcpy(b + l.resource, &material, sizeof(material));
    if (l.resourceName >= 0) std::memset(b + l.resourceName, 0, sizeof(uint64_t));   // NAME_None: the object names the art
    b[l.drawAs] = kDrawBox;
    if (l.imageType >= 0) b[l.imageType] = kImageFullColor;
    const float m[4] = {margin, margin, margin, margin};
    std::memcpy(b + l.margin, m, sizeof(m));
    std::memcpy(b + l.tint + l.tintColor, &tint, sizeof(tint));
}

// A widget's own current struct value, as bytes.
bool CopyOut(void* widget, int32_t at, int32_t size, std::vector<uint8_t>& out) {
    if (!widget || at < 0 || size <= 0 || !R::IsLive(widget)) return false;
    out.assign(reinterpret_cast<const uint8_t*>(widget) + at, reinterpret_cast<const uint8_t*>(widget) + at + size);
    return true;
}

bool Apply(void* widget, void* fn, const wchar_t* param, const std::vector<uint8_t>& blob, const char* what) {
    ParamFrame f(fn);
    const int32_t at = f.ParamOffset(param);
    if (at < 0 || at + static_cast<int32_t>(blob.size()) > f.FrameSize()) {
        UE_LOGE("native_brush: %s does not take a %zu-byte '%ls' (offset %d, frame %d) -- nothing applied", what,
                blob.size(), param, at, f.FrameSize());
        return false;
    }
    if (!f.SetRaw(param, blob.data(), static_cast<int32_t>(blob.size())) || !Call(widget, f)) {
        UE_LOGE("native_brush: %s was refused by the engine", what);
        return false;
    }
    return true;
}

}  // namespace

bool LoadArt(Art& out) {
    out.background = Load(g_assets[0]);
    out.border = Load(g_assets[1]);
    out.button = Load(g_assets[2]);
    out.clickSound = Load(g_assets[3]);
    out.rolloverSound = Load(g_assets[4]);
    return out.background && out.border && out.button && out.clickSound && out.rolloverSound;
}

bool SetImageBox(void* image, void* material, const FLinearColor& tint, float margin) {
    if (!image || !material || !Resolve()) return false;
    const Layout& l = g_layout;
    std::vector<uint8_t> blob;
    if (!CopyOut(image, l.imageBrush, l.brushSize, blob)) return false;
    WriteBox(blob, 0, material, tint, margin);
    return Apply(image, l.setBrushFn, L"InBrush", blob, "UImage::SetBrush");
}

bool SetImageCell(void* image, void* texture, float u0, float v0, float u1, float v1, float px) {
    if (!image || !texture || !Resolve()) return false;
    const Layout& l = g_layout;
    if (l.uvRegion < 0 || l.uvMin < 0 || l.uvMax < 0 || l.uvValid < 0) return false;
    std::vector<uint8_t> blob;
    if (!CopyOut(image, l.imageBrush, l.brushSize, blob)) return false;
    // The box writer sets the resource, the tint and the margin; the cell takes its own draw type, size and region after it.
    WriteBox(blob, 0, texture, FLinearColor{1.f, 1.f, 1.f, 1.f}, 0.f);
    blob[l.drawAs] = kDrawImage;
    const float size[2] = {px, px};
    std::memcpy(blob.data() + l.imageSize, size, sizeof(size));
    const float min[2] = {u0, v0}, max[2] = {u1, v1};
    std::memcpy(blob.data() + l.uvRegion + l.uvMin, min, sizeof(min));
    std::memcpy(blob.data() + l.uvRegion + l.uvMax, max, sizeof(max));
    blob[l.uvRegion + l.uvValid] = 1;
    return Apply(image, l.setBrushFn, L"InBrush", blob, "UImage::SetBrush");
}

bool ReadImageCell(void* image, ImageCell& out) {
    out = ImageCell{};
    if (!Resolve()) return false;
    const Layout& l = g_layout;
    if (l.uvRegion < 0 || l.uvMin < 0 || l.uvMax < 0 || l.uvValid < 0) return false;
    std::vector<uint8_t> blob;
    if (!CopyOut(image, l.imageBrush, l.brushSize, blob)) return false;
    float min[2] = {}, max[2] = {};
    std::memcpy(&out.resource, blob.data() + l.resource, sizeof(out.resource));
    std::memcpy(min, blob.data() + l.uvRegion + l.uvMin, sizeof(min));
    std::memcpy(max, blob.data() + l.uvRegion + l.uvMax, sizeof(max));
    out.u0 = min[0];
    out.v0 = min[1];
    out.u1 = max[0];
    out.v1 = max[1];
    out.regionValid = blob[l.uvRegion + l.uvValid] != 0;
    return true;
}

bool SetButtonStyle(void* button, const ButtonLook& look) {
    if (!button || !look.face || !Resolve()) return false;
    const Layout& l = g_layout;
    std::vector<uint8_t> blob;
    if (!CopyOut(button, l.buttonStyle, l.styleSize, blob)) return false;
    const float h = look.hoverTint, p = look.pressedTint;
    const FLinearColor tints[4] = {{1.f, 1.f, 1.f, 1.f}, {h, h, h, 1.f}, {p, p, p, 1.f}, {p, p, p, 1.f}};
    for (int i = 0; i < 4; ++i) WriteBox(blob, l.brushAt[i], look.face, tints[i], look.margin);
    // The game's message box takes no press offset: both paddings are zero.
    std::memset(blob.data() + l.normalPad, 0, 4 * sizeof(float));
    std::memset(blob.data() + l.pressedPad, 0, 4 * sizeof(float));
    // A sound keeps its resource object; the trailing cache is the engine's, rebuilt from the object when first played.
    const int32_t at[2] = {l.pressedSound, l.hoveredSound};
    void* const sounds[2] = {look.clickSound, look.rolloverSound};
    for (int i = 0; i < 2; ++i) {
        std::memset(blob.data() + at[i], 0, static_cast<size_t>(l.soundSize));
        std::memcpy(blob.data() + at[i] + l.soundResource, &sounds[i], sizeof(void*));
    }
    return Apply(button, l.setStyleFn, L"InStyle", blob, "UButton::SetStyle");
}

bool RunSelftest() {
    static int s_verdict = -1;   // latched: the first call decides
    if (s_verdict >= 0) return s_verdict == 1;
    Art art;
    const bool loaded = LoadArt(art);
    bool ok = loaded;
    const char* piece = loaded ? nullptr : "an asset did not load (named above)";
    void* const outer = ue_wrap::engine::GetWorldContext();
    void* const imgCls = R::FindClass(L"Image");
    void* const btnCls = R::FindClass(P::name::ButtonClass);
    void* const image = (ok && outer && imgCls) ? ue_wrap::object_spawn::SpawnObject(imgCls, outer) : nullptr;
    void* const button = (ok && outer && btnCls) ? ue_wrap::object_spawn::SpawnObject(btnCls, outer) : nullptr;
    if (ok && (!image || !button)) { ok = false; piece = "a throwaway Image or Button did not spawn"; }
    if (ok && !Resolve()) { ok = false; piece = "the reflected layout"; }
    if (ok && !SetImageBox(image, art.background, FLinearColor{1.f, 1.f, 1.f, 1.f})) { ok = false; piece = "UImage::SetBrush"; }
    ButtonLook look;
    look.face = art.button; look.clickSound = art.clickSound; look.rolloverSound = art.rolloverSound;
    if (ok && !SetButtonStyle(button, look)) { ok = false; piece = "UButton::SetStyle"; }
    if (ok) {
        const Layout& l = g_layout;
        auto at = [](void* w, int32_t off) { return *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(w) + off); };
        if (at(image, l.imageBrush + l.resource) != art.background ||
            reinterpret_cast<const uint8_t*>(image)[l.imageBrush + l.drawAs] != kDrawBox) {
            ok = false; piece = "the brush read back differs";
        } else if (at(button, l.buttonStyle + l.brushAt[0] + l.resource) != art.button ||
                   at(button, l.buttonStyle + l.pressedSound + l.soundResource) != art.clickSound ||
                   at(button, l.buttonStyle + l.hoveredSound + l.soundResource) != art.rolloverSound) {
            ok = false; piece = "the style read back differs";
        }
    }
    s_verdict = ok ? 1 : 0;
    if (ok) UE_LOGI("native_brush: selftest PASS (the three materials and two sounds loaded; one brush and one style built and read back)");
    else    UE_LOGE("native_brush: selftest FAIL -- %s", piece ? piece : "?");
    return ok;
}

}  // namespace ue_wrap::slate_brush
