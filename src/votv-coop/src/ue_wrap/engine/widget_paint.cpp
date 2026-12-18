// ue_wrap/engine/widget_paint.cpp -- see ue_wrap/engine/widget_paint.h.

#include "ue_wrap/engine/widget_paint.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::umg {
namespace {

namespace R = reflection;

// Resolved once per class and function pair, and a miss said once.
struct FnCache {
    const wchar_t* cls;
    const wchar_t* fn;
    void*          ptr;
    bool           tried;
};

void* Resolve(FnCache& c) {
    if (c.ptr || c.tried) return c.ptr;
    c.tried = true;
    void* const k = R::FindClass(c.cls);
    c.ptr = k ? R::FindFunction(k, c.fn) : nullptr;
    if (!c.ptr) UE_LOGE("widget_paint: %ls::%ls unresolved -- FindFunction matches the OWNING class only", c.cls, c.fn);
    return c.ptr;
}

FnCache g_paintGeom  {L"Widget",                L"GetPaintSpaceGeometry", nullptr, false};
FnCache g_toViewport {L"SlateBlueprintLibrary", L"LocalToViewport",       nullptr, false};
FnCache g_localSize  {L"SlateBlueprintLibrary", L"GetLocalSize",          nullptr, false};
FnCache g_scale      {L"WidgetLayoutLibrary",   L"GetViewportScale",      nullptr, false};

// A library's default object, found once: the lookup walks the whole object array, and the object never moves.
void* DefaultObjectOf(const wchar_t* cls) {
    void* const cdo = R::FindClassDefaultObject(cls);
    if (!cdo) UE_LOGE("widget_paint: %ls has no default object", cls);
    return cdo;
}

void* SlateLibrary() {
    static void* const lib = DefaultObjectOf(L"SlateBlueprintLibrary");
    return lib;
}

void* LayoutLibrary() {
    static void* const lib = DefaultObjectOf(L"WidgetLayoutLibrary");
    return lib;
}

// The geometry's byte span is measured in LocalToViewport's frame, between it and the parameter after it; the paint-space frame holds
// nothing but the returned geometry at offset 0, and GetLocalSize's frame must agree on the span, or no read is made.
bool ReadPaintGeometry(void* widget, ParamFrame& toViewport, std::vector<uint8_t>& blob) {
    void* const geomFn = Resolve(g_paintGeom);
    if (!geomFn) return false;
    // The world context comes first in LocalToViewport's frame, so the span is from the geometry to the coordinate after it.
    const int32_t geomAt = toViewport.ParamOffset(L"Geometry");
    const int32_t geomBytes = toViewport.ParamOffset(L"LocalCoordinate") - geomAt;
    if (geomAt < 0 || geomBytes <= 0) {
        UE_LOGE("widget_paint: LocalToViewport's 'Geometry' (%d) and 'LocalCoordinate' do not give a span (%d) -- the signature differs",
                geomAt, geomBytes);
        return false;
    }
    ParamFrame geom(geomFn);
    if (geom.FrameSize() < geomBytes) {
        UE_LOGE("widget_paint: GetPaintSpaceGeometry's frame is %d bytes but a geometry is %d -- refusing to read past it",
                geom.FrameSize(), geomBytes);
        return false;
    }
    if (!Call(widget, geom)) return false;
    blob.assign(static_cast<size_t>(geomBytes), 0);
    return geom.GetRaw(L"ReturnValue", blob.data(), geomBytes);
}

bool LocalSize(void* lib, const std::vector<uint8_t>& blob, FVector2D& out) {
    void* const fn = Resolve(g_localSize);
    if (!fn) return false;
    const int32_t geomBytes = static_cast<int32_t>(blob.size());
    ParamFrame f(fn);
    if (f.ParamOffset(L"Geometry") != 0 || f.ParamOffset(L"ReturnValue") != geomBytes) {
        UE_LOGE("widget_paint: GetLocalSize disagrees on the geometry's span (Geometry@%d, ReturnValue@%d, span %d)",
                f.ParamOffset(L"Geometry"), f.ParamOffset(L"ReturnValue"), geomBytes);
        return false;
    }
    if (!f.SetRaw(L"Geometry", blob.data(), geomBytes) || !Call(lib, f)) return false;
    out = f.Get<FVector2D>(L"ReturnValue");
    return true;
}

// One local point of the geometry, in the viewport's pixels.
bool PixelOf(void* lib, void* worldCtx, const std::vector<uint8_t>& blob, const FVector2D& local, FVector2D& out) {
    void* const fn = Resolve(g_toViewport);
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.SetRaw(L"Geometry", blob.data(), static_cast<int32_t>(blob.size()))) return false;
    f.Set<void*>(L"WorldContextObject", worldCtx);
    f.Set<FVector2D>(L"LocalCoordinate", local);
    if (!Call(lib, f)) return false;
    out = f.Get<FVector2D>(L"PixelPosition");
    return true;
}

}  // namespace

bool PaintRectPx(void* widget, void* worldCtx, FVector2D& outTopLeft, FVector2D& outSize) {
    void* const lib = SlateLibrary();
    void* const toViewport = Resolve(g_toViewport);
    if (!widget || !worldCtx || !lib || !toViewport) return false;
    ParamFrame probe(toViewport);
    std::vector<uint8_t> blob;
    if (!ReadPaintGeometry(widget, probe, blob)) return false;
    FVector2D local{}, topLeft{}, bottomRight{};
    if (!LocalSize(lib, blob, local)) return false;
    if (!PixelOf(lib, worldCtx, blob, FVector2D{0.f, 0.f}, topLeft)) return false;
    if (!PixelOf(lib, worldCtx, blob, local, bottomRight)) return false;
    outTopLeft = topLeft;
    outSize = FVector2D{bottomRight.X - topLeft.X, bottomRight.Y - topLeft.Y};
    return true;
}

bool ViewportScale(void* worldCtx, float& out) {
    void* const fn = Resolve(g_scale);
    void* const lib = LayoutLibrary();
    if (!worldCtx || !fn || !lib) return false;
    ParamFrame f(fn);
    if (!f.Set<void*>(L"WorldContextObject", worldCtx) || !Call(lib, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::umg
