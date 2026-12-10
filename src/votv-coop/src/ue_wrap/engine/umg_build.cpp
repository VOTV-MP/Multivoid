
// ue_wrap/engine/umg_build.cpp -- see ue_wrap/engine/umg_build.h.

#include "ue_wrap/engine/umg_build.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>
#include <cwchar>
#include <vector>

namespace ue_wrap::umg {
namespace {

namespace P = profile;
namespace R = reflection;

struct FnCache {
    const wchar_t* cls;
    const wchar_t* fn;
    void*          ptr;
    bool           tried;
};

void* Resolve(FnCache& c) {
    if (c.ptr || c.tried) return c.ptr;
    c.tried = true;
    void* k = R::FindClass(c.cls);
    if (!k) {
        UE_LOGE("umg: class '%ls' not found -- '%ls' is unavailable this session", c.cls, c.fn);
        return nullptr;
    }
    c.ptr = R::FindFunction(k, c.fn);
    if (!c.ptr)
        UE_LOGE("umg: %ls::%ls unresolved", c.cls, c.fn);
    return c.ptr;
}

FnCache g_addChild     {L"PanelWidget",   L"AddChild",         nullptr, false};
FnCache g_removeChild  {L"PanelWidget",   L"RemoveChild",      nullptr, false};
FnCache g_clearChildren{P::name::PanelWidgetClass, P::name::ClearChildrenFn, nullptr, false};
FnCache g_childCount   {L"PanelWidget",   L"GetChildrenCount", nullptr, false};
FnCache g_childAt      {L"PanelWidget",   L"GetChildAt",       nullptr, false};
FnCache g_childIndex   {L"PanelWidget",   L"GetChildIndex",    nullptr, false};
FnCache g_swSetIdx     {L"WidgetSwitcher", L"SetActiveWidgetIndex", nullptr, false};
FnCache g_swGetIdx     {L"WidgetSwitcher", L"GetActiveWidgetIndex", nullptr, false};
FnCache g_imgTint      {L"Image",          L"SetBrushTintColor",    nullptr, false};
FnCache g_imgSetTex    {L"Image",          L"SetBrushFromTexture",  nullptr, false};
FnCache g_sbHeight     {L"SizeBox",        L"SetHeightOverride",    nullptr, false};
FnCache g_sbWidth      {L"SizeBox",        L"SetWidthOverride",     nullptr, false};
FnCache g_sbMaxWidth   {L"SizeBox",        L"SetMaxDesiredWidth",   nullptr, false};
FnCache g_scStretch    {L"ScaleBox",       L"SetStretch",           nullptr, false};
FnCache g_scDir        {L"ScaleBox",       L"SetStretchDirection",  nullptr, false};
FnCache g_setClip      {L"Widget",         L"SetClipping",          nullptr, false};
FnCache g_scrollSet    {L"ScrollBox",      L"SetScrollOffset",      nullptr, false};
FnCache g_scrollGet    {L"ScrollBox",      L"GetScrollOffset",      nullptr, false};
FnCache g_scrollEnd    {L"ScrollBox",      L"GetScrollOffsetOfEnd", nullptr, false};
FnCache g_scrollFrac   {L"ScrollBox",      L"GetViewOffsetFraction", nullptr, false};
FnCache g_cachedGeom   {L"Widget",         L"GetCachedGeometry",    nullptr, false};
FnCache g_getVis       {L"Widget",         L"GetVisibility",        nullptr, false};
FnCache g_getEnabled   {P::name::WidgetClass, P::name::WidgetGetIsEnabledFn, nullptr, false};
FnCache g_getParent    {L"Widget",         L"GetParent",            nullptr, false};
FnCache g_localSize    {L"SlateBlueprintLibrary", L"GetLocalSize",   nullptr, false};
FnCache g_absSize      {L"SlateBlueprintLibrary", L"GetAbsoluteSize", nullptr, false};
FnCache g_localToAbs   {L"SlateBlueprintLibrary", L"LocalToAbsolute", nullptr, false};
FnCache g_screenToAbs  {L"SlateBlueprintLibrary", L"ScreenToWidgetAbsolute", nullptr, false};
FnCache g_importTex    {L"KismetRenderingLibrary", L"ImportBufferAsTexture2D", nullptr, false};
FnCache g_setContent   {L"ContentWidget",  L"SetContent",           nullptr, false};

}  // namespace

bool SetContent(void* contentWidget, void* child) {
    void* fn = Resolve(g_setContent);
    if (!contentWidget || !child || !fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"Content", child);
    return Call(contentWidget, f);
}

void* AddChild(void* panel, void* child) {
    void* fn = Resolve(g_addChild);
    if (!panel || !child || !fn) return nullptr;
    ParamFrame f(fn);
    f.Set<void*>(L"Content", child);
    if (!Call(panel, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool RemoveChild(void* panel, void* child) {
    void* fn = Resolve(g_removeChild);
    if (!panel || !child || !fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"Content", child);
    if (!Call(panel, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool ClearChildren(void* panel) {
    void* fn = Resolve(g_clearChildren);
    if (!panel || !fn) return false;
    ParamFrame f(fn);
    return Call(panel, f);
}

int32_t ChildCount(void* panel) {
    void* fn = Resolve(g_childCount);
    if (!panel || !fn) return -1;
    ParamFrame f(fn);
    if (!Call(panel, f)) return -1;
    return f.Get<int32_t>(L"ReturnValue");
}

void* ChildAt(void* panel, int32_t index) {
    void* fn = Resolve(g_childAt);
    if (!panel || !fn || index < 0) return nullptr;
    ParamFrame f(fn);
    f.Set<int32_t>(L"Index", index);
    if (!Call(panel, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

int32_t IndexOfChild(void* panel, void* child) {
    void* fn = Resolve(g_childIndex);
    if (!panel || !child || !fn) return -1;
    ParamFrame f(fn);
    f.Set<void*>(L"Content", child);
    if (!Call(panel, f)) return -1;
    return f.Get<int32_t>(L"ReturnValue");
}

bool SwitcherSetIndex(void* switcher, int32_t index) {
    void* fn = Resolve(g_swSetIdx);
    if (!switcher || !fn || index < 0) return false;
    ParamFrame f(fn);
    f.Set<int32_t>(L"Index", index);
    return Call(switcher, f);
}

bool WidgetIsEnabled(void* widget) {
    void* fn = Resolve(g_getEnabled);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    if (!Call(widget, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

uint8_t WidgetVisibility(void* widget) {
    void* fn = Resolve(g_getVis);
    if (!widget || !fn) return 255;
    ParamFrame f(fn);
    if (!Call(widget, f)) return 255;
    return f.Get<uint8_t>(L"ReturnValue");
}

bool SetScrollOffset(void* scrollBox, float offset) {
    void* fn = Resolve(g_scrollSet);
    if (!scrollBox || !fn) return false;
    ParamFrame f(fn);
    if (!f.Set<float>(L"NewScrollOffset", offset)) return false;
    return Call(scrollBox, f);
}

bool ScrollOffset(void* scrollBox, float& out) {
    void* fn = Resolve(g_scrollGet);
    if (!scrollBox || !fn) return false;
    ParamFrame f(fn);
    if (!Call(scrollBox, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

bool ScrollOffsetOfEnd(void* scrollBox, float& out) {
    void* fn = Resolve(g_scrollEnd);
    if (!scrollBox || !fn) return false;
    ParamFrame f(fn);
    if (!Call(scrollBox, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

void CloneButtonStyle(void* dstButton, void* srcButton) {
    if (!dstButton || !srcButton) return;
    auto* d = reinterpret_cast<uint8_t*>(dstButton);
    auto* s = reinterpret_cast<uint8_t*>(srcButton);
    CloneStyle(d, P::off::UButton_WidgetStyle, s, P::off::UButton_WidgetStyle,
               P::off::FButtonStyle_Size, P::off::FButtonStyleBrushes, 4);
    std::memset(d + P::off::UButton_WidgetStyle + P::off::FButtonStyle_PressedSlateSound +
                P::off::FSlateSound_CacheStart, 0,
                P::off::FSlateSound_Size - P::off::FSlateSound_CacheStart);
    std::memset(d + P::off::UButton_WidgetStyle + P::off::FButtonStyle_HoveredSlateSound +
                P::off::FSlateSound_CacheStart, 0,
                P::off::FSlateSound_Size - P::off::FSlateSound_CacheStart);
    *reinterpret_cast<FLinearColor*>(d + P::off::UButton_ColorAndOpacity) =
        *reinterpret_cast<FLinearColor*>(s + P::off::UButton_ColorAndOpacity);
    *reinterpret_cast<FLinearColor*>(d + P::off::UButton_BackgroundColor) =
        *reinterpret_cast<FLinearColor*>(s + P::off::UButton_BackgroundColor);
}

void LogVisibilityChain(const char* tag, void* widget) {
    void* visFn = Resolve(g_getVis);
    void* parFn = Resolve(g_getParent);
    if (!widget || !visFn || !parFn) return;
    static const char* kNames[] = {"Visible", "Collapsed", "Hidden",
                                   "HitTestInvisible", "SelfHitTestInvisible"};
    void* w = widget;
    for (int depth = 0; w && depth < 12; ++depth) {
        uint8_t vis = 255;
        {
            ParamFrame f(visFn);
            if (Call(w, f)) vis = f.Get<uint8_t>(L"ReturnValue");
        }
        UE_LOGW("umg: %s chain[%d] %ls '%ls' visibility=%u (%s)", tag, depth,
                R::ClassNameOf(w).c_str(), R::ToString(R::NameOf(w)).c_str(), vis,
                vis < 5 ? kNames[vis] : "UNREAD");
        ParamFrame p(parFn);
        w = Call(w, p) ? p.Get<void*>(L"ReturnValue") : nullptr;
    }
}

bool CursorToWidgetAbsolute(const FVector2D& screenPos, FVector2D& out) {
    void* fn = Resolve(g_screenToAbs);
    if (!fn) return false;
    static void* const sLib = [] { return R::FindClassDefaultObject(L"SlateBlueprintLibrary"); }();
    if (!sLib) return false;
    void* ctx = ue_wrap::engine::GetWorldContext();
    if (!ctx) return false;

    ParamFrame f(fn);
    if (f.ParamOffset(L"ScreenPosition") < 0 || f.ParamOffset(L"AbsoluteCoordinate") < 0) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGE("umg: ScreenToWidgetAbsolute unexpected signature");
        }
        return false;
    }
    f.Set<void*>(L"WorldContextObject", ctx);
    f.Set<FVector2D>(L"ScreenPosition", screenPos);
    if (f.ParamOffset(L"bIncludeWindowPosition") >= 0)
        f.Set<bool>(L"bIncludeWindowPosition", false);
    if (!Call(sLib, f)) return false;
    out = f.Get<FVector2D>(L"AbsoluteCoordinate");
    return true;
}

namespace {

void* SlateLibrary() {
    static void* const sLib = [] {
        void* lib = R::FindClassDefaultObject(L"SlateBlueprintLibrary");
        if (!lib) UE_LOGE("umg: SlateBlueprintLibrary has no CDO -- widget geometry unavailable");
        return lib;
    }();
    return sLib;
}

bool ReadCachedGeometry(void* widget, ParamFrame& abs, std::vector<uint8_t>& blob) {
    void* geomFn = Resolve(g_cachedGeom);
    if (!widget || !geomFn) return false;
    const int32_t geomBytes = abs.ParamOffset(L"LocalCoordinate");
    if (geomBytes <= 0) return false;
    ParamFrame geom(geomFn);
    if (geom.FrameSize() < geomBytes) return false;
    if (!Call(widget, geom)) return false;
    blob.assign(static_cast<size_t>(geomBytes), 0);
    return geom.GetRaw(L"ReturnValue", blob.data(), geomBytes);
}

bool GeometrySize(void* lib, FnCache& which, const std::vector<uint8_t>& blob, FVector2D& out) {
    void* fn = Resolve(which);
    if (!fn) return false;
    const int32_t geomBytes = static_cast<int32_t>(blob.size());
    ParamFrame size(fn);
    if (size.ParamOffset(L"Geometry") != 0 || size.ParamOffset(L"ReturnValue") != geomBytes)
        return false;
    if (!size.SetRaw(L"Geometry", blob.data(), geomBytes)) return false;
    if (!Call(lib, size)) return false;
    out = size.Get<FVector2D>(L"ReturnValue");
    return true;
}

void* TryLowEntryBytesToImage(const uint8_t* data, size_t size) {
    static void* const sLeCdo = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
    static void* const sLeFn  = sLeCdo ? R::FindFunction(R::ClassOf(sLeCdo), L"BytesToImage") : nullptr;
    if (!sLeCdo || !sLeFn) return nullptr;

    struct RawByteArray { const uint8_t* Data; int32_t Num; int32_t Max; };
    RawByteArray arr{data, static_cast<int32_t>(size), static_cast<int32_t>(size)};

    // Detect image format from header magic (PNG=0, JPEG=1, BMP=2 in LowEntry ELowEntryImageFormat).
    uint8_t fmt = 0;
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) fmt = 1;
    else if (size >= 2 && data[0] == 'B' && data[1] == 'M') fmt = 2;

    ParamFrame f(sLeFn);
    if (!f.valid()) return nullptr;

    std::wstring retName;
    for (const R::StructFieldInfo& fi : R::EnumerateStructFields(sLeFn)) {
        if (fi.name == L"ReturnValue") {
            retName = fi.name;
        } else if (fi.size == 16 && fi.name != L"ReturnValue") {
            f.SetRaw(fi.name.c_str(), &arr, static_cast<int32_t>(sizeof(arr)));
        } else if (fi.size == 1) {
            f.Set<uint8_t>(fi.name.c_str(), fmt);
        } else if (fi.size == 4) {
            if (::_wcsicmp(fi.name.c_str(), L"Index") == 0)
                f.Set<int32_t>(fi.name.c_str(), 0);
            else if (::_wcsicmp(fi.name.c_str(), L"Length") == 0)
                f.Set<int32_t>(fi.name.c_str(), static_cast<int32_t>(size));
        }
    }
    if (retName.empty() || !Call(sLeCdo, f)) return nullptr;
    return f.Get<void*>(retName.c_str());
}

}  // namespace

bool WidgetScreenRect(void* widget, FVector2D& outTopLeft, FVector2D& outSize, float* outScale) {
    void* absFn = Resolve(g_localToAbs);
    void* lib = SlateLibrary();
    if (!widget || !absFn || !lib) return false;
    ParamFrame abs(absFn);
    std::vector<uint8_t> blob;
    if (!ReadCachedGeometry(widget, abs, blob)) return false;
    FVector2D size{}, local{};
    if (!GeometrySize(lib, g_absSize, blob, size)) return false;
    if (outScale && !GeometrySize(lib, g_localSize, blob, local)) return false;
    if (!abs.SetRaw(L"Geometry", blob.data(), static_cast<int32_t>(blob.size()))) return false;
    abs.Set<FVector2D>(L"LocalCoordinate", FVector2D{0.f, 0.f});
    if (!Call(lib, abs)) return false;
    outSize    = size;
    outTopLeft = abs.Get<FVector2D>(L"ReturnValue");
    if (outScale)
        *outScale = local.Y > 0.f ? size.Y / local.Y : (local.X > 0.f ? size.X / local.X : 0.f);
    return true;
}

bool WidgetLocalSize(void* widget, FVector2D& outSize) {
    void* absFn = Resolve(g_localToAbs);
    void* lib = SlateLibrary();
    if (!widget || !absFn || !lib) return false;
    ParamFrame abs(absFn);
    std::vector<uint8_t> blob;
    if (!ReadCachedGeometry(widget, abs, blob)) return false;
    return GeometrySize(lib, g_localSize, blob, outSize);
}

bool ViewOffsetFraction(void* scrollBox, float& out) {
    void* fn = Resolve(g_scrollFrac);
    if (!scrollBox || !fn) return false;
    ParamFrame f(fn);
    if (!Call(scrollBox, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

int32_t SwitcherIndex(void* switcher) {
    void* fn = Resolve(g_swGetIdx);
    if (!switcher || !fn) return -1;
    ParamFrame f(fn);
    if (!Call(switcher, f)) return -1;
    return f.Get<int32_t>(L"ReturnValue");
}

void ZeroBrushHandles(void* styleBase, const size_t* brushOffsets, int brushCount) {
    if (!styleBase || !brushOffsets) return;
    auto* base = reinterpret_cast<uint8_t*>(styleBase);
    for (int i = 0; i < brushCount; ++i)
        std::memset(base + brushOffsets[i] + P::off::FSlateBrush_ResourceHandle, 0,
                    P::off::FSlateBrush_HandleSize);
}

bool CloneStyle(void* dst, size_t dstOff, void* src, size_t srcOff, size_t styleSize,
                const size_t* brushOffsets, int brushCount) {
    if (!dst || !src || styleSize == 0) return false;
    auto* d = reinterpret_cast<uint8_t*>(dst) + dstOff;
    auto* s = reinterpret_cast<uint8_t*>(src) + srcOff;
    std::memcpy(d, s, styleSize);
    ZeroBrushHandles(d, brushOffsets, brushCount);
    return true;
}

bool SetImageTint(void* image, const FLinearColor& tint) {
    void* fn = Resolve(g_imgTint);
    if (!image || !fn) return false;
    uint8_t sc[0x28] = {};
    std::memcpy(sc, &tint, sizeof(FLinearColor));
    ParamFrame f(fn);
    f.SetRaw(L"TintColor", sc, sizeof(sc));
    return Call(image, f);
}

bool SetImageTintRaw(void* image, const FLinearColor& tint) {
    if (!image) return false;
    auto* b = reinterpret_cast<uint8_t*>(image) + P::off::UImage_Brush;
    *reinterpret_cast<FLinearColor*>(b + P::off::FSlateBrush_TintColor) = tint;
    *(b + P::off::FSlateBrush_TintColor + P::off::FSlateColor_ColorUseRule) = 0;
    return true;
}

void* CreateTextureFromImageBytes(const uint8_t* data, size_t size) {
    if (!data || size == 0 || size > 16u * 1024u * 1024u) return nullptr;

    void* fn = Resolve(g_importTex);
    static void* const sLib = R::FindClassDefaultObject(L"KismetRenderingLibrary");
    void* ctx = ue_wrap::engine::GetWorldContext();
    if (fn && sLib && ctx) {
        ParamFrame f(fn);
        if (f.valid() && f.ParamOffset(L"WorldContextObject") >= 0 &&
            f.ParamOffset(L"Buffer") >= 0 && f.ParamOffset(L"ReturnValue") >= 0) {
            struct RawByteArray { const uint8_t* Data; int32_t Num; int32_t Max; };
            RawByteArray arr{data, static_cast<int32_t>(size), static_cast<int32_t>(size)};
            f.Set<void*>(L"WorldContextObject", ctx);
            f.SetRaw(L"Buffer", &arr, static_cast<int32_t>(sizeof(arr)));
            if (Call(sLib, f)) {
                void* tex = f.Get<void*>(L"ReturnValue");
                if (tex) return tex;
            }
        }
    }

    void* leTex = TryLowEntryBytesToImage(data, size);
    if (!leTex) {
        UE_LOGW("umg: CreateTextureFromImageBytes failed for %zu bytes (magic=%02X %02X %02X %02X)",
                size,
                size > 0 ? data[0] : 0, size > 1 ? data[1] : 0,
                size > 2 ? data[2] : 0, size > 3 ? data[3] : 0);
    }
    return leTex;
}

bool SetImageTexture(void* image, void* texture2D, bool matchSize) {
    void* fn = Resolve(g_imgSetTex);
    if (!image || !fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"Texture") < 0) return false;
    f.Set<void*>(L"Texture", texture2D);
    if (f.ParamOffset(L"bMatchSize") >= 0) f.Set<bool>(L"bMatchSize", matchSize);
    return Call(image, f);
}

bool SetSizeBoxHeight(void* sizeBox, float height) {
    void* fn = Resolve(g_sbHeight);
    if (!sizeBox || !fn) return false;
    ParamFrame f(fn);
    f.Set<float>(L"InHeightOverride", height);
    return Call(sizeBox, f);
}

bool SetSizeBoxWidth(void* sizeBox, float width) {
    void* fn = Resolve(g_sbWidth);
    if (!sizeBox || !fn) return false;
    ParamFrame f(fn);
    f.Set<float>(L"InWidthOverride", width);
    return Call(sizeBox, f);
}

bool SetSizeBoxMaxWidth(void* sizeBox, float width) {
    void* fn = Resolve(g_sbMaxWidth);
    if (!sizeBox || !fn) return false;
    ParamFrame f(fn);
    f.Set<float>(L"InMaxDesiredWidth", width);
    return Call(sizeBox, f);
}

bool SetScaleBoxFit(void* scaleBox, uint8_t stretch, uint8_t direction) {
    void* fnStretch = Resolve(g_scStretch);
    void* fnDir = Resolve(g_scDir);
    if (!scaleBox || !fnStretch || !fnDir) return false;
    ParamFrame s(fnStretch);
    s.Set<uint8_t>(L"InStretch", stretch);
    ParamFrame d(fnDir);
    d.Set<uint8_t>(L"InStretchDirection", direction);
    return Call(scaleBox, s) && Call(scaleBox, d);
}

bool SetClipping(void* widget, uint8_t clipping) {
    void* fn = Resolve(g_setClip);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    f.Set<uint8_t>(L"InClipping", clipping);
    return Call(widget, f);
}

bool StyleTextBlock(void* textBlock, int32_t fontSize, const FLinearColor& color,
                    uint8_t justify) {
    if (!textBlock) return false;
    static void* sFont = nullptr;
    static int   sFontTries = 0;
    if (!sFont && sFontTries < 16) {
        sFont = R::FindObject(P::name::MenuFontName, P::name::FontClassName);
        ++sFontTries;
    }
    auto* d = reinterpret_cast<uint8_t*>(textBlock);
    auto* font = d + P::off::UTextBlock_Font;
    if (sFont) *reinterpret_cast<void**>(font) = sFont;
    *reinterpret_cast<int32_t*>(font + P::off::FSlateFontInfo_Size) = fontSize;
    *reinterpret_cast<int32_t*>(font + P::off::FSlateFontInfo_OutlineSettings +
                                P::off::FFontOutlineSettings_OutlineSize) = 0;
    *reinterpret_cast<FLinearColor*>(d + P::off::UTextBlock_ColorAndOpacity) = color;
    *(d + P::off::UTextBlock_ColorAndOpacity + P::off::FSlateColor_ColorUseRule) = 0;
    *(d + P::off::UTextLayoutWidget_Justification) = justify;
    *reinterpret_cast<FVector2D*>(d + P::off::UTextBlock_ShadowOffset) = FVector2D{2.f, 2.f};
    *reinterpret_cast<FLinearColor*>(d + P::off::UTextBlock_ShadowColorAndOpacity) =
        FLinearColor{0.f, 0.f, 0.f, 1.f};
    return true;
}

bool SetSlotAlign(void* slot, size_t hAlignOff, size_t vAlignOff, uint8_t h, uint8_t v) {
    if (!slot) return false;
    auto* s = reinterpret_cast<uint8_t*>(slot);
    *(s + hAlignOff) = h;
    *(s + vAlignOff) = v;
    return true;
}

bool SetAutoWrapText(void* textBlock, bool wrap) {
    if (!textBlock) return false;
    static void* const sFn = [] {
        void* c = R::FindClass(P::name::TextBlockClass);
        return c ? R::FindFunction(c, L"SetAutoWrapText") : nullptr;
    }();
    if (!sFn) return false;
    ParamFrame f(sFn);
    f.Set<bool>(L"InAutoTextWrap", wrap);
    return Call(textBlock, f);
}

namespace {

void* SlotSetter(void* slot, const wchar_t* fnName) {
    void* cls = R::ClassOf(slot);
    if (!cls) return nullptr;
    struct Entry { void* cls; const wchar_t* fn; void* ptr; };
    static Entry sCache[16] = {};
    static int   sCount = 0;
    for (int i = 0; i < sCount; ++i)
        if (sCache[i].cls == cls && std::wcscmp(sCache[i].fn, fnName) == 0) return sCache[i].ptr;
    void* ptr = R::FindFunction(cls, fnName);
    if (sCount < 16) sCache[sCount++] = Entry{cls, fnName, ptr};
    return ptr;
}

}  // namespace

bool SetSlotHAlignLive(void* slot, uint8_t h) {
    if (!slot) return false;
    void* fn = SlotSetter(slot, L"SetHorizontalAlignment");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<uint8_t>(L"InHorizontalAlignment", h);
    return Call(slot, f);
}

bool SetSlotPaddingLive(void* slot, float left, float top, float right, float bottom) {
    if (!slot) return false;
    void* fn = SlotSetter(slot, L"SetPadding");
    if (!fn) return false;
    ParamFrame f(fn);
    const float margin[4] = {left, top, right, bottom};
    if (!f.SetRaw(L"InPadding", margin, static_cast<int32_t>(sizeof(margin)))) return false;
    return Call(slot, f);
}

bool WidgetDesiredSize(void* widget, FVector2D& out) {
    if (!widget) return false;
    static FnCache sCache{P::name::WidgetClass, L"GetDesiredSize", nullptr, false};
    void* const sFn = Resolve(sCache);
    if (!sFn) return false;
    ParamFrame f(sFn);
    if (!Call(widget, f)) return false;
    out = f.Get<FVector2D>(L"ReturnValue");
    return true;
}

bool SetRenderTranslation(void* widget, const FVector2D& translation) {
    if (!widget) return false;
    static FnCache sCache{P::name::WidgetClass, L"SetRenderTranslation", nullptr, false};
    void* const sFn = Resolve(sCache);
    if (!sFn) return false;
    ParamFrame f(sFn);
    f.Set<FVector2D>(L"Translation", translation);
    return Call(widget, f);
}

}  // namespace ue_wrap::umg