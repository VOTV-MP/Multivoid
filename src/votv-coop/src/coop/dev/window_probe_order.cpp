// coop/dev/window_probe_order.cpp -- MEASURE 2 of the window probe: does the order of two overlapping dabs show in the pixels?
//
// rt_w itself is never written: the window's canvas session belongs to its own Canvas event, and a draw into the live target
// could not be taken back. A scratch render target of the window's size and format (the board's makeRT shape, format 3)
// takes a copy of rt_w (K2_DrawTexture, opaque) and then the dabs, drawn with the brush material instance the stroke lane
// replays with, at the sponge's brush opacity. Two bases are measured: rt_w as it stands, and rt_w under a grime layer of the
// window's own dirt material, so the dabs have something to wipe whatever rt_w holds.

#include "window_probe_detail.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine_component.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::window_probe::detail {

bool g_inMeasure = false;

namespace {

namespace R = ue_wrap::reflection;
namespace WB = ue_wrap::whiteboard_draw;
namespace WC = ue_wrap::window_canvas;
using ue_wrap::FVector2D;

constexpr float kDabSize = 75.f;
constexpr float kBrushOpac = 0.6f;   // 0.4 x strength 1.5: the dry sponge's dab
const FVector2D kDabA{700.f, 200.f};
const FVector2D kDabB{730.f, 230.f};   // 30 px diagonal from A: the two 75 px squares overlap
const FVector2D kGrimeAt{560.f, 60.f};
constexpr float kGrimeSize = 360.f;

struct Square {
    void* material;
    FVector2D at;
    float size;
};

// One canvas on `rt`, every square drawn in order in it, then closed. False when the canvas did not open or a draw did not run.
bool DrawSquares(void* window, void* rt, const std::vector<Square>& squares) {
    void* const canvasCls = R::FindClass(L"Canvas");
    void* const drawFn = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawMaterial") : nullptr;
    WB::Canvas cv;
    if (!drawFn || !WB::BeginCanvasOn(window, rt, cv)) return false;
    bool ok = true;
    for (const Square& s : squares) {
        ue_wrap::ParamFrame f(drawFn);
        ok = f.valid() && f.Set<void*>(L"RenderMaterial", s.material) && f.Set<FVector2D>(L"ScreenPosition", s.at) &&
             f.Set<FVector2D>(L"ScreenSize", FVector2D{s.size, s.size}) &&
             f.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f}) &&
             f.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f}) && f.Set<float>(L"Rotation", 0.f) &&
             f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f}) && ue_wrap::Call(cv.canvas, f) && ok;
    }
    return WB::EndCanvas(window, cv) && ok;
}

bool Read(void* rt, std::vector<uint8_t>& px, const char*& why) {
    WB::FlushRenderThread();
    int32_t w = 0, h = 0;
    why = nullptr;
    return WB::ReadTargetPixels(rt, px, w, h, &why);
}

uint64_t Hash(const std::vector<uint8_t>& b) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) h = (h ^ c) * 1099511628211ull;
    return h;
}

struct Diff {
    int maxChannel = 0;
    size_t pixels = 0;
};

Diff Compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    Diff d;
    if (a.size() != b.size()) {
        d.maxChannel = 256;
        return d;
    }
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
        int px = 0;
        for (size_t c = 0; c < 4; ++c) px = (std::max)(px, std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c])));
        if (px) ++d.pixels;
        d.maxChannel = (std::max)(d.maxChannel, px);
    }
    return d;
}

// One base: `grime` null for rt_w as it stands. Fills the detail line and `maxdiff`; false with `why` when a step failed.
bool OneBase(void* window, void* src, void* scratch, int32_t w, int32_t h, void* brush, void* grime, const char* label,
             int& maxdiff, std::string& why) {
    const char* readWhy = nullptr;
    std::vector<uint8_t> base, ab, ba;
    auto prepare = [&]() {
        if (WB::DrawTexture(window, scratch, src, w, h, WB::Blend::Opaque) != WB::DrawResult::Drawn) return false;
        return !grime || DrawSquares(window, scratch, {Square{grime, kGrimeAt, kGrimeSize}});
    };
    if (!prepare() || !Read(scratch, base, readWhy)) {
        why = std::string(label) + ": the scratch base did not draw or read";
        return false;
    }
    if (!prepare() || !DrawSquares(window, scratch, {Square{brush, kDabA, kDabSize}, Square{brush, kDabB, kDabSize}}) ||
        !Read(scratch, ab, readWhy)) {
        why = std::string(label) + ": the A then B draw did not run or read";
        return false;
    }
    if (!prepare() || !DrawSquares(window, scratch, {Square{brush, kDabB, kDabSize}, Square{brush, kDabA, kDabSize}}) ||
        !Read(scratch, ba, readWhy)) {
        why = std::string(label) + ": the B then A draw did not run or read";
        return false;
    }
    const Diff order = Compare(ab, ba);
    const Diff touched = Compare(base, ab);
    maxdiff = order.maxChannel;
    UE_LOGI("%s: m2 base=%s %dx%d hash(A,B)=%016llx hash(B,A)=%016llx maxdiff=%d differing_px=%zu dabs_changed_px=%zu "
            "base_hash=%016llx", kTag, label, w, h, static_cast<unsigned long long>(Hash(ab)),
            static_cast<unsigned long long>(Hash(ba)), order.maxChannel, order.pixels, touched.pixels,
            static_cast<unsigned long long>(Hash(base)));
    return true;
}

}  // namespace

void MeasureDabOrder(void* window, std::string& result) {
    g_inMeasure = true;
    result = "UNMEASURABLE";
    const int32_t offRt = window ? R::FindPropertyOffset(R::ClassOf(window), L"rt_w") : -1;
    const int32_t offSize = window ? R::FindPropertyOffset(R::ClassOf(window), L"size") : -1;
    void* const src = offRt >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(window) + offRt) : nullptr;
    int32_t dim[2] = {0, 0};
    if (offSize >= 0) std::memcpy(dim, static_cast<const uint8_t*>(window) + offSize, sizeof(dim));
    void* const brush = WC::BrushMaterial(window);
    void* const grime = R::FindObject(L"mat_cleanbrush_glassdirt");
    if (!src || !R::IsLive(src) || dim[0] <= 0 || dim[1] <= 0 || !brush || !grime) {
        result = "UNMEASURABLE (rt_w, size, the brush or the dirt material did not resolve)";
        g_inMeasure = false;
        return;
    }
    ue_wrap::engine::SetScalarParameterValue(brush, L"opac", kBrushOpac);
    ue_wrap::engine::SetScalarParameterValue(brush, L"col", 0.f);
    void* const scratch = WB::CreateTarget(window, dim[0], dim[1]);
    std::string why;
    int asIs = -1, grimed = -1;
    int copyDiff = -1;
    if (!scratch) {
        result = "UNMEASURABLE (the scratch render target was not made)";
        g_inMeasure = false;
        return;
    }
    {   // the scratch copy against rt_w itself: what the opaque copy loses
        std::vector<uint8_t> a, b;
        const char* rw = nullptr;
        if (WB::DrawTexture(window, scratch, src, dim[0], dim[1], WB::Blend::Opaque) == WB::DrawResult::Drawn &&
            Read(scratch, a, rw) && Read(src, b, rw))
            copyDiff = Compare(a, b).maxChannel;
    }
    const bool one = OneBase(window, src, scratch, dim[0], dim[1], brush, nullptr, "as_is", asIs, why);
    std::string why2;
    const bool two = OneBase(window, src, scratch, dim[0], dim[1], brush, grime, "grimed", grimed, why2);
    g_inMeasure = false;
    if (!one || !two) {
        result = "UNMEASURABLE (" + (one ? why2 : why) + ")";
        return;
    }
    char b[240];
    std::snprintf(b, sizeof(b), "order_visible=%s (maxdiff as_is=%d grimed=%d of 255; scratch copy vs rt_w maxdiff=%d; on a scratch "
                  "target, rt_w untouched)", (asIs > 0 || grimed > 0) ? "YES" : "no", asIs, grimed, copyDiff);
    result = b;
}

}  // namespace coop::dev::window_probe::detail
