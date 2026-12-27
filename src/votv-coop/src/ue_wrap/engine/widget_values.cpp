// ue_wrap/engine/widget_values.cpp -- see ue_wrap/engine/widget_values.h.

#include "ue_wrap/engine/widget_values.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <chrono>
#include <cstdint>
#include <cstring>

namespace ue_wrap::umg {
namespace {

namespace P = profile;
namespace R = reflection;

// Resolved once per class and function pair. A miss is asked again after a second, never sooner (a class the engine has not
// listed yet is not an answer, and a lookup every tick is a scan); it is said once.
struct FnCache {
    const wchar_t* cls;
    const wchar_t* fn;
    void*          ptr;
    uint64_t       retryAtMs;
    bool           said;
};

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void* Resolve(FnCache& c) {
    if (c.ptr) return c.ptr;
    const uint64_t now = NowMs();
    if (c.retryAtMs != 0 && now < c.retryAtMs) return nullptr;
    c.retryAtMs = now + 1000;
    void* const k = R::FindClass(c.cls);
    c.ptr = k ? R::FindFunction(k, c.fn) : nullptr;
    if (!c.ptr && !c.said) {
        c.said = true;
        UE_LOGE("widget_values: %ls::%ls unresolved -- FindFunction matches the OWNING class only", c.cls, c.fn);
    }
    return c.ptr;
}

FnCache g_renderScale {P::name::WidgetClass,       L"SetRenderScale",                nullptr, 0, false};
FnCache g_percent     {L"ProgressBar",             L"SetPercent",                    nullptr, 0, false};
FnCache g_fill        {L"ProgressBar",             L"SetFillColorAndOpacity",        nullptr, 0, false};
FnCache g_position    {P::name::UserWidgetClass,   P::name::SetPositionInViewportFn, nullptr, 0, false};
FnCache g_alignment   {P::name::UserWidgetClass,   P::name::SetAlignmentInViewportFn, nullptr, 0, false};
FnCache g_inViewport  {P::name::UserWidgetClass,   L"IsInViewport",                  nullptr, 0, false};
FnCache g_prepass     {P::name::WidgetClass,       L"ForceLayoutPrepass",            nullptr, 0, false};
FnCache g_angle       {P::name::WidgetClass,       L"SetRenderTransformAngle",       nullptr, 0, false};
FnCache g_pivot       {P::name::WidgetClass,       L"SetRenderTransformPivot",       nullptr, 0, false};
FnCache g_brush       {L"Image",                   L"SetBrush",                      nullptr, 0, false};

// Where the image size sits in an FSlateBrush, from reflection: resolved once; -1 until it resolves.
int32_t BrushImageSizeAt() {
    static const int32_t at = [] {
        void* const image = R::FindClass(L"Image");
        void* const brush = image ? R::PropertyInnerStruct(image, L"Brush") : nullptr;
        return brush ? R::FindPropertyOffset(brush, L"ImageSize") : -1;
    }();
    return at;
}

// Where a text block's outline sits, from reflection: the block's Font, the font info's OutlineSettings, and the outline's
// size and colour. Resolved once; `ok` only when each equals the dump's.
struct OutlineAt {
    bool    tried = false;
    bool    ok = false;
    int32_t size = -1;     // from the block's start to the outline's size
    int32_t color = -1;    // from the block's start to the outline's colour
};
OutlineAt g_outline;

bool ResolveOutline() {
    if (g_outline.tried) return g_outline.ok;
    void* const tb = R::FindClass(P::name::TextBlockClass);
    void* const font = tb ? R::PropertyInnerStruct(tb, L"Font") : nullptr;
    void* const outline = font ? R::PropertyInnerStruct(font, L"OutlineSettings") : nullptr;
    if (!outline) return false;   // a class not listed yet is not an answer: asked again at the next write
    g_outline.tried = true;
    const int32_t fontAt = R::FindPropertyOffset(tb, L"Font");
    const int32_t outlineAt = R::FindPropertyOffset(font, L"OutlineSettings");
    const int32_t sizeAt = R::FindPropertyOffset(outline, L"OutlineSize");
    const int32_t colorAt = R::FindPropertyOffset(outline, L"OutlineColor");
    const bool same = fontAt == static_cast<int32_t>(P::off::UTextBlock_Font) &&
                      outlineAt == static_cast<int32_t>(P::off::FSlateFontInfo_OutlineSettings) &&
                      sizeAt == static_cast<int32_t>(P::off::FFontOutlineSettings_OutlineSize) &&
                      colorAt == static_cast<int32_t>(P::off::FFontOutlineSettings_OutlineColor);
    if (!same) {
        UE_LOGE("widget_values: the text outline's layout differs from the dump (Font 0x%X, OutlineSettings 0x%X, size 0x%X, "
                "colour 0x%X) -- no outline is written", fontAt, outlineAt, sizeAt, colorAt);
        return false;
    }
    g_outline.size = fontAt + outlineAt + sizeAt;
    g_outline.color = fontAt + outlineAt + colorAt;
    g_outline.ok = true;
    return true;
}

// Where a text block's typeface name sits: the block's Font plus the font info's TypefaceFontName. Resolved once; set only
// when reflection agrees with the dump.
int32_t g_typefaceAt = -1;
bool    g_typefaceTried = false;

bool ResolveTypeface() {
    if (g_typefaceTried) return g_typefaceAt >= 0;
    void* const tb = R::FindClass(P::name::TextBlockClass);
    void* const font = tb ? R::PropertyInnerStruct(tb, L"Font") : nullptr;
    if (!font) return false;   // a class not listed yet is not an answer: asked again at the next write
    g_typefaceTried = true;
    const int32_t fontAt = R::FindPropertyOffset(tb, L"Font");
    const int32_t nameAt = R::FindPropertyOffset(font, L"TypefaceFontName");
    if (fontAt != static_cast<int32_t>(P::off::UTextBlock_Font) ||
        nameAt != static_cast<int32_t>(P::off::FSlateFontInfo_TypefaceFontName)) {
        UE_LOGE("widget_values: the text typeface's layout differs from the dump (Font 0x%X, TypefaceFontName 0x%X) -- no "
                "typeface is written", fontAt, nameAt);
        return false;
    }
    g_typefaceAt = fontAt + nameAt;
    return true;
}

}  // namespace

bool SetTextTypeface(void* textBlock, const wchar_t* faceName) {
    if (!textBlock || !faceName || !*faceName || !ResolveTypeface()) return false;
    *reinterpret_cast<R::FName*>(static_cast<uint8_t*>(textBlock) + g_typefaceAt) = fname_utils::StringToFName(faceName);
    return true;
}

bool SetTextWrapAt(void* textBlock, float width) {
    // TextBlock is the engine's own class, listed before any widget of ours is made.
    static const int32_t at = [] {
        void* const k = R::FindClass(P::name::TextBlockClass);
        return k ? R::FindPropertyOffset(k, L"WrapTextAt") : -1;
    }();
    // ETextWrappingPolicy 1: a word longer than the line breaks inside itself.
    static const int32_t policyAt = [] {
        void* const k = R::FindClass(P::name::TextBlockClass);
        return k ? R::FindPropertyOffset(k, L"WrappingPolicy") : -1;
    }();
    if (!textBlock || at < 0) return false;
    *reinterpret_cast<float*>(static_cast<uint8_t*>(textBlock) + at) = width;
    if (policyAt >= 0) *(static_cast<uint8_t*>(textBlock) + policyAt) = 1;
    return true;
}

bool SetTextOutline(void* textBlock, int32_t sizePx, const FLinearColor& rgba) {
    if (!textBlock || !ResolveOutline()) return false;
    auto* const b = static_cast<uint8_t*>(textBlock);
    *reinterpret_cast<int32_t*>(b + g_outline.size) = sizePx;
    *reinterpret_cast<FLinearColor*>(b + g_outline.color) = rgba;
    return true;
}

bool CallOneValue(void* obj, const wchar_t* cls, const wchar_t* fnName, const void* value, int32_t size) {
    void* const c = R::FindClass(cls);
    void* const fn = c ? R::FindFunction(c, fnName) : nullptr;
    if (!obj || !fn) return false;
    for (const R::ParamInfo& p : R::FunctionParams(fn)) {
        if (p.flags & P::cpf::ReturnParm) continue;
        if (p.size != size) return false;
        ParamFrame f(fn);
        return f.SetRaw(p.name.c_str(), value, size) && Call(obj, f);
    }
    return false;
}

bool SetRenderScale(void* widget, float scale) {
    void* const fn = Resolve(g_renderScale);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D both{scale, scale};
    return f.SetRaw(L"Scale", &both, sizeof(both)) && Call(widget, f);
}

bool SetProgressPercent(void* bar, float percent) {
    void* const fn = Resolve(g_percent);
    if (!bar || !fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"InPercent", percent) && Call(bar, f);
}

bool SetProgressFillColor(void* bar, const FLinearColor& rgba) {
    void* const fn = Resolve(g_fill);
    if (!bar || !fn) return false;
    ParamFrame f(fn);
    return f.SetRaw(L"InColor", &rgba, sizeof(rgba)) && Call(bar, f);
}

bool SetPositionInViewport(void* userWidget, float x, float y) {
    void* const fn = Resolve(g_position);
    if (!userWidget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D at{x, y};
    f.SetRaw(L"Position", &at, sizeof(at));
    f.Set<bool>(L"bRemoveDPIScale", true);   // pixels from the projection, not DPI-scaled units
    return Call(userWidget, f);
}

bool SizeBoxWidthOverride(void* sizeBox, float& out) {
    static const int32_t at = [] {
        void* const c = R::FindClass(L"SizeBox");
        return c ? R::FindPropertyOffset(c, L"WidthOverride") : -1;
    }();
    if (!sizeBox || at < 0) return false;
    out = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(sizeBox) + at);
    return true;
}

bool IsInViewport(void* userWidget, bool& out) {
    void* const fn = Resolve(g_inViewport);
    if (!userWidget || !fn) return false;
    ParamFrame f(fn);
    if (!Call(userWidget, f)) return false;
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

bool ForceLayoutPrepass(void* widget) {
    void* const fn = Resolve(g_prepass);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    return Call(widget, f);
}

bool SetRenderTransformAngle(void* widget, float degrees) {
    void* const fn = Resolve(g_angle);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"Angle", degrees) && Call(widget, f);
}

bool SetRenderTransformPivot(void* widget, float x, float y) {
    void* const fn = Resolve(g_pivot);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D at{x, y};
    return f.SetRaw(L"Pivot", &at, sizeof(at)) && Call(widget, f);
}

bool SetBrush(void* image, const void* brush, float sizePx) {
    void* const fn = Resolve(g_brush);
    const int32_t sizeAt = BrushImageSizeAt();
    if (!image || !brush || !fn) return false;
    ParamFrame f(fn);
    const int32_t at = f.ParamOffset(L"InBrush");
    constexpr size_t kBytes = P::off::FSlateBrush_Size;
    if (at < 0 || at + static_cast<int32_t>(kBytes) > f.FrameSize() || sizeAt < 0 ||
        sizeAt + static_cast<int32_t>(sizeof(FVector2D)) > static_cast<int32_t>(kBytes)) {
        UE_LOGE("widget_values: Image::SetBrush does not take a %zu-byte brush as 'InBrush' (offset %d, image size at %d) -- no brush set",
                kBytes, at, sizeAt);
        return false;
    }
    // A copy of the game's brush: its unreflected shared handle is zeroed (the engine fills it when the brush is first drawn;
    // a copied one would share the game's count), and the image size is the caller's.
    uint8_t blob[kBytes];
    std::memcpy(blob, brush, kBytes);
    std::memset(blob + P::off::FSlateBrush_ResourceHandle, 0, P::off::FSlateBrush_HandleSize);
    const FVector2D size{sizePx, sizePx};
    std::memcpy(blob + sizeAt, &size, sizeof(size));
    return f.SetRaw(L"InBrush", blob, static_cast<int32_t>(kBytes)) && Call(image, f);
}

bool SetAlignmentInViewport(void* userWidget, float x, float y) {
    void* const fn = Resolve(g_alignment);
    if (!userWidget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D at{x, y};
    return f.SetRaw(L"Alignment", &at, sizeof(at)) && Call(userWidget, f);
}

}  // namespace ue_wrap::umg
