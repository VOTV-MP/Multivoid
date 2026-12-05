// coop/dev/custompic_measure_capture.cpp -- the custom-picture measure drill's capture: a texture drawn into a render target of
// S px on the long side and encoded by the whiteboard's own LowEntry capture, and the facts one capture says.
//
// The capture is `ue_wrap::whiteboard_draw`'s: CreateRenderTarget2D as the board's makeRT makes it, K2_DrawTexture over the
// whole target in one canvas, the render thread flushed, then TextureRenderTarget2DToBytes at format 1, quality 1 (the board's
// own encode). The time is split where the engine splits it: the draw and the flush (`ms_draw`), then the encode (`ms_encode`),
// which is LowEntry's readback of the target and its PNG compression in one call. The strict PNG walk
// (coop/object_content/formats/png.cpp) is run over the bytes with the bound the whiteboard derives, and the 2 MiB lane ceiling
// is said apart. The sources and the loop over them are custompic_measure_sources.cpp.

#include "custompic_measure_detail.h"

#include "coop/net/crc32.h"
#include "coop/object_content/formats/png.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace R = ue_wrap::reflection;
namespace OC = coop::object_content;

constexpr size_t kLaneCeiling = 2u << 20;   // object_content kCeilingBytes

double NowSec() {
    static const double freq = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / freq;
}

const char* DrawWhy(WB::DrawResult d) {
    switch (d) {
    case WB::DrawResult::Unavailable: return "K2_DrawTexture or the whiteboard class table did not resolve";
    case WB::DrawResult::NoCanvas: return "the render target's canvas did not open";
    case WB::DrawResult::DrawFailed: return "K2_DrawTexture did not run";
    default: return "the draw did not run";
    }
}

const char* WalkName(OC::FormatResult r) {
    switch (r) {
    case OC::FormatResult::Ok: return "ok";
    case OC::FormatResult::Grammar: return "grammar";
    case OC::FormatResult::AllowList: return "allowlist";
    case OC::FormatResult::Dimensions: return "dimensions";
    }
    return "unknown";
}

}  // namespace

bool TextureSize(void* tex, int32_t& w, int32_t& h, std::string& how) {
    struct Pair {
        const wchar_t* x;
        const wchar_t* y;
        bool isFloat;
        const char* name;
    };
    static const Pair kPairs[] = {{L"Blueprint_GetSizeX", L"Blueprint_GetSizeY", false, "Blueprint_GetSizeX/Y"},
                                  {L"GetSurfaceWidth", L"GetSurfaceHeight", true, "GetSurfaceWidth/Height"}};
    for (const wchar_t* clsName : {L"Texture2D", L"Texture"}) {
        void* const cls = R::FindClass(clsName);
        if (!cls) continue;
        for (const Pair& p : kPairs) {
            void* const fx = R::FindFunction(cls, p.x);
            void* const fy = R::FindFunction(cls, p.y);
            if (!fx || !fy) continue;
            double v[2] = {0, 0};
            bool ran = true;
            for (int k = 0; k < 2; ++k) {
                ue_wrap::ParamFrame f(k ? fy : fx);
                if (!f.valid() || !ue_wrap::Call(tex, f)) { ran = false; break; }
                v[k] = p.isFloat ? static_cast<double>(f.Get<float>(L"ReturnValue")) : static_cast<double>(f.Get<int32_t>(L"ReturnValue"));
            }
            if (!ran || v[0] < 1 || v[1] < 1) continue;
            w = static_cast<int32_t>(v[0]);
            h = static_cast<int32_t>(v[1]);
            how = p.name;
            return true;
        }
    }
    return false;
}

void TargetSize(int32_t srcW, int32_t srcH, int32_t side, int32_t& w, int32_t& h) {
    w = side;
    h = side;
    if (srcW <= 0 || srcH <= 0) return;   // no size accessor: square
    if (srcW >= srcH) h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(side) * srcH / srcW)));
    else w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(side) * srcW / srcH)));
}

// One fresh target, the texture drawn on it, the render thread flushed, the target encoded.
bool TakeCapture(void* world, void* tex, int32_t w, int32_t h, Capture& out) {
    out = Capture{};
    out.w = w;
    out.h = h;
    const double t0 = NowSec();
    void* const rt = WB::CreateTarget(world, w, h);
    if (!rt) {
        out.why = "CreateRenderTarget2D did not run (the whiteboard class table does not resolve, or the call refused)";
        return false;
    }
    const double t1 = NowSec();
    const WB::DrawResult d = WB::DrawTexture(world, rt, tex, w, h);
    if (d != WB::DrawResult::Drawn) {
        out.why = DrawWhy(d);
        return false;
    }
    WB::FlushRenderThread();
    const double t2 = NowSec();
    if (!WB::EncodeTarget(rt, 1, 1, out.png) || out.png.empty()) {
        out.why = "LowEntry's TextureRenderTarget2DToBytes did not run";
        return false;
    }
    const double t3 = NowSec();
    out.rtMs = (t1 - t0) * 1000.0;
    out.msDraw = (t2 - t1) * 1000.0;
    out.msEncode = (t3 - t2) * 1000.0;
    out.crc = coop::net::Crc32(out.png.data(), out.png.size());
    out.ok = true;
    return true;
}

const char* WalkAnswer(const uint8_t* png, size_t len, int32_t w, int32_t h) {
    OC::ObjectFacts facts;
    facts.width = static_cast<uint32_t>(w);
    facts.height = static_cast<uint32_t>(h);
    facts.boundBytes = static_cast<uint32_t>((static_cast<uint64_t>(w) * 4u + 1u) * static_cast<uint64_t>(h) + 1024u);
    return WalkName(OC::formats::WalkPng(png, len, facts));
}

void ReportSize(int src, int32_t side, const Capture& a, const Capture& b) {
    char key[56];
    auto K = [&](const char* tail) {
        std::snprintf(key, sizeof(key), "cp.src%d.S%d.%s", src, side, tail);
        return key;
    };
    if (!a.ok) {
        std::snprintf(key, sizeof(key), "cp.src%d.S%d", src, side);
        Skipped(key, a.why);
        return;
    }
    Fact(K("dims"), "%dx%d", a.w, a.h);
    Fact(K("bytes"), "%zu", a.png.size());
    Fact(K("ms_draw"), "%.1f (draw + render-thread flush; the target's creation %.1f ms apart)", a.msDraw, a.rtMs);
    Fact(K("ms_encode"), "%.1f (LowEntry's readback and PNG compression in one call)", a.msEncode);
    Fact(K("crc"), "%08x", a.crc);
    if (b.ok) {
        Fact(K("crc2"), "%08x", b.crc);
        Fact(K("deterministic"), "%s", a.crc == b.crc && a.png.size() == b.png.size() ? "yes" : "no");
    } else {
        std::snprintf(key, sizeof(key), "cp.src%d.S%d.crc2", src, side);
        Skipped(key, b.why);
    }
    Fact(K("walk"), "%s", WalkAnswer(a.png.data(), a.png.size(), a.w, a.h));
    Fact(K("fits2mib"), "%s (%zu of %zu)", a.png.size() <= kLaneCeiling ? "yes" : "no", a.png.size(), kLaneCeiling);
}

}  // namespace coop::dev::custompic_measure::detail
