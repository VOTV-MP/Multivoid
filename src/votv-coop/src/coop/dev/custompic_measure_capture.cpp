// coop/dev/custompic_measure_capture.cpp -- the custom-picture measure drill's M1: a game texture drawn into a render target of
// S px on the long side and encoded by the whiteboard's own LowEntry capture, at S in {512, 1024, 2048}.
//
// The source is the first entry of the gamemode's `posters` when the player's Assets folder filled it, else a cooked
// picture texture loaded by its /Game path (the frames' and the posters' own built-in pictures, lib::getPosters and
// lib::Get Custom Pic). The capture is `ue_wrap::whiteboard_draw`'s: CreateRenderTarget2D as the board's makeRT makes it,
// K2_DrawTexture over the whole target in one canvas, then TextureRenderTarget2DToBytes at format 1, quality 1 (the board's
// own encode). Each S is captured twice on two fresh targets, so the second CRC reads the determinism. The strict PNG walk
// (coop/object_content/formats/png.cpp) is run over the bytes with the bound the whiteboard derives, and the 2 MiB lane ceiling is
// said apart. One capture per drill tick.

#include "custompic_measure_detail.h"

#include "coop/net/crc32.h"
#include "coop/object_content/formats/png.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace R = ue_wrap::reflection;
namespace OC = coop::object_content;

constexpr int32_t kSizes[] = {512, 1024, 2048};
constexpr int kSizeCount = static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0]));
constexpr size_t kLaneCeiling = 2u << 20;   // object_content kCeilingBytes

// The cooked pictures tried when the gamemode's list is empty, in order: a frame's own first horizontal picture
// (lib::Get Custom Pic's base set) and a poster's first (lib::getPosters).
struct Builtin {
    const wchar_t* path;
    const char* name;
};
constexpr Builtin kBuiltins[] = {
    {L"/Game/textures/pictures/horizontal/pic_h_0.pic_h_0", "built-in pic_h_0 (textures/pictures/horizontal)"},
    {L"/Game/meshes/poster/tex_poster_0.tex_poster_0", "built-in tex_poster_0 (meshes/poster)"},
};

struct Source {
    void* tex = nullptr;
    std::string what;
    int32_t w = 0, h = 0;
    bool dimsKnown = false;
};

enum class Ph : uint8_t { Source, CapA, CapB, Next, Done };
Ph g_ph = Ph::Source;
int g_i = 0;               // the size index
Source g_src;
Capture g_a;               // the size's first capture, held until its second runs

double NowSec() {
    static const double freq = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / freq;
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

namespace {

std::string Narrow(const wchar_t* w) {
    std::string out;
    for (; *w; ++w) out += static_cast<char>(*w);
    return out;
}

// The first non-null entry of the gamemode's `posters`, or null with `note` saying why not.
void* GamemodePoster(std::string& note) {
    void* const gm = R::FindObjectByClass(L"mainGamemode_C");
    if (!gm || !R::IsLive(gm)) {
        note = "no mainGamemode_C";
        return nullptr;
    }
    const int32_t off = R::FindPropertyOffset(R::ClassOf(gm), L"posters");
    if (off < 0) {
        note = "mainGamemode_C has no `posters`";
        return nullptr;
    }
    const auto* view = reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const uint8_t*>(gm) + off);
    char buf[80];
    std::snprintf(buf, sizeof(buf), "`posters` holds %d", view->num);
    note = buf;
    if (view->num <= 0 || !view->data) return nullptr;
    void* const first = reinterpret_cast<void* const*>(view->data)[0];
    return first && R::IsLive(first) ? first : nullptr;
}

bool FindSource() {
    std::string note;
    void* tex = GamemodePoster(note);
    if (tex) {
        g_src.tex = tex;
        g_src.what = "gamemode posters[0] (the player's own file)";
    } else {
        Note("source: the gamemode's list gives none (%s); trying the cooked pictures", note.c_str());
        for (const Builtin& b : kBuiltins) {
            void* const loaded = ue_wrap::asset_load::LoadObjectByPath(b.path);
            if (loaded && R::IsLive(loaded)) {
                g_src.tex = loaded;
                g_src.what = b.name;
                break;
            }
            Note("source: %s did not load", Narrow(b.path).c_str());
        }
    }
    if (!g_src.tex) return false;
    std::string how;
    g_src.dimsKnown = TextureSize(g_src.tex, g_src.w, g_src.h, how);
    Fact("cp.source", "%s", g_src.what.c_str());
    if (g_src.dimsKnown) Fact("cp.source.dims", "%dx%d (by %s)", g_src.w, g_src.h, how.c_str());
    else Fact("cp.source.dims", "unknown (no size accessor resolved on Texture2D or Texture): every capture is square");
    return true;
}

const char* DrawWhy(WB::DrawResult d) {
    switch (d) {
    case WB::DrawResult::Unavailable: return "K2_DrawTexture or the whiteboard class table did not resolve";
    case WB::DrawResult::NoCanvas: return "the render target's canvas did not open";
    case WB::DrawResult::DrawFailed: return "K2_DrawTexture did not run";
    default: return "the draw did not run";
    }
}

// One fresh target, the texture drawn on it, the render thread flushed, the target encoded.
bool TakeCapture(void* world, int32_t side, Capture& out) {
    out = Capture{};
    int32_t w = side, h = side;
    if (g_src.dimsKnown) {
        if (g_src.w >= g_src.h) h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(side) * g_src.h / g_src.w)));
        else w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(side) * g_src.w / g_src.h)));
    }
    out.w = w;
    out.h = h;
    const double t0 = NowSec();
    void* const rt = WB::CreateTarget(world, w, h);
    if (!rt) {
        out.why = "CreateRenderTarget2D did not run (the whiteboard class table does not resolve, or the call refused)";
        return false;
    }
    const double t1 = NowSec();
    const WB::DrawResult d = WB::DrawTexture(world, rt, g_src.tex, w, h);
    if (d != WB::DrawResult::Drawn) {
        out.why = DrawWhy(d);
        return false;
    }
    WB::FlushRenderThread();
    if (!WB::EncodeTarget(rt, 1, 1, out.png) || out.png.empty()) {
        out.why = "LowEntry's TextureRenderTarget2DToBytes did not run";
        return false;
    }
    const double t2 = NowSec();
    out.rtMs = (t1 - t0) * 1000.0;
    out.ms = (t2 - t1) * 1000.0;
    out.crc = coop::net::Crc32(out.png.data(), out.png.size());
    out.ok = true;
    return true;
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

void ReportSize(int32_t side, const Capture& a, const Capture& b) {
    char key[40];
    auto K = [&](const char* tail) {
        std::snprintf(key, sizeof(key), "cp.S%d.%s", side, tail);
        return key;
    };
    if (!a.ok) {
        std::snprintf(key, sizeof(key), "cp.S%d", side);
        Skipped(key, a.why);
        return;
    }
    Fact(K("dims"), "%dx%d", a.w, a.h);
    Fact(K("bytes"), "%zu", a.png.size());
    Fact(K("ms"), "%.1f (draw + flush + encode; the target's creation %.1f ms apart)", a.ms, a.rtMs);
    Fact(K("crc"), "%08x", a.crc);
    if (b.ok) {
        Fact(K("crc2"), "%08x", b.crc);
        Fact(K("deterministic"), "%s", a.crc == b.crc && a.png.size() == b.png.size() ? "yes" : "no");
    } else {
        std::snprintf(key, sizeof(key), "cp.S%d.crc2", side);
        Skipped(key, b.why);
    }
    OC::ObjectFacts facts;
    facts.width = static_cast<uint32_t>(a.w);
    facts.height = static_cast<uint32_t>(a.h);
    facts.boundBytes = static_cast<uint32_t>((static_cast<uint64_t>(a.w) * 4u + 1u) * static_cast<uint64_t>(a.h) + 1024u);
    Fact(K("walk"), "%s", WalkName(OC::formats::WalkPng(a.png.data(), a.png.size(), facts)));
    Fact(K("fits2mib"), "%s (%zu of %zu)", a.png.size() <= kLaneCeiling ? "yes" : "no", a.png.size(), kLaneCeiling);
}

}  // namespace

int StepCapture(void* world, Capture& s1024) {
    switch (g_ph) {
    case Ph::Source:
        if (!FindSource()) {
            Skipped("cp.M1", "no source texture: the gamemode's posters is empty and no cooked picture loaded");
            s1024 = Capture{};
            s1024.why = "no source texture";
            g_ph = Ph::Done;
            return 1;
        }
        g_ph = Ph::CapA;
        return 0;
    case Ph::CapA:
        TakeCapture(world, kSizes[g_i], g_a);
        if (kSizes[g_i] == 1024) s1024 = g_a;
        g_ph = Ph::CapB;
        return 0;
    case Ph::CapB: {
        Capture b;
        if (g_a.ok) TakeCapture(world, kSizes[g_i], b);
        ReportSize(kSizes[g_i], g_a, b);
        g_ph = Ph::Next;
        return 0;
    }
    case Ph::Next:
        if (++g_i >= kSizeCount) {
            g_ph = Ph::Done;
            return 1;
        }
        g_ph = Ph::CapA;
        return 0;
    case Ph::Done:
        return 1;
    }
    return 1;
}

}  // namespace coop::dev::custompic_measure::detail
