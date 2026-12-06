// coop/dev/custompic_measure_raw.cpp -- the custom-picture measure drill's raw leg: what moving the PNG encode off the game
// thread would cost, and what a client pays to decode the result.
//
// A source is drawn into a fresh render target and the render thread flushed. The game thread then reads the target's pixels
// alone (`ue_wrap::whiteboard_draw::ReadTargetPixels`: LowEntry's TextureRenderTarget2DToPixels, since this game build's
// KismetRenderingLibrary has no ReadRenderTargetRaw), timed apart from any encode. A worker thread swaps the FColor bytes (B, G, R, A) to
// RGBA and encodes them with miniz's `tdefl_write_image_to_png_file_in_memory` (vendored miniz, deflate level 6, four
// channels): miniz writes the signature, IHDR, one IDAT and IEND, which is the layout the strict walk allows. The worker is a
// std::thread of the drill's own, started and joined per encode: the tree's one worker (the bulk transfer's) is private to
// the session's bulk hub and takes only typed receive and send jobs. The game thread joins it in the drill only, and the
// time inside the thread is said apart from the game thread's wall time around the thread's whole life. The PNG is walked
// by the whiteboard lane's strict walk, compared in bytes with LowEntry's encode of the same size, and decoded by LowEntry's
// BytesToImage on the game thread as a client would. The first source's 1024 px PNG is then inflated on a worker and made a texture
// by LowEntry's PixelsToTexture2D (the raw-texture timing).

#include "custompic_measure_detail.h"

#include "coop/object_content/formats/png_decode.h"
#include "ue_wrap/actors/whiteboard.h"

#include "miniz.h"

#include <windows.h>

#include <cstdio>
#include <thread>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace WB = ue_wrap::whiteboard_draw;

double NowSec() {
    static const double freq = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / freq;
}

// What the worker thread reads and writes; the game thread touches it only before the thread starts and after it is joined.
struct Job {
    const std::vector<uint8_t>* bgra = nullptr;
    int32_t w = 0, h = 0;
    std::vector<uint8_t> png;
    double msSwizzle = 0.0;
    double msMiniz = 0.0;
    bool ok = false;
};

void Work(Job* j) {
    const double t0 = NowSec();
    std::vector<uint8_t> rgba(j->bgra->size());
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        rgba[i] = (*j->bgra)[i + 2];
        rgba[i + 1] = (*j->bgra)[i + 1];
        rgba[i + 2] = (*j->bgra)[i];
        rgba[i + 3] = (*j->bgra)[i + 3];
    }
    const double t1 = NowSec();
    size_t len = 0;
    void* const png = tdefl_write_image_to_png_file_in_memory(rgba.data(), j->w, j->h, 4, &len);
    const double t2 = NowSec();
    if (png && len > 0) {
        j->png.assign(static_cast<const uint8_t*>(png), static_cast<const uint8_t*>(png) + len);
        j->ok = true;
    }
    if (png) mz_free(png);
    j->msSwizzle = (t1 - t0) * 1000.0;
    j->msMiniz = (t2 - t1) * 1000.0;
}

// The raw-texture leg's worker: a PNG decoded to pixels by the bounded decode the receive path uses (miniz inflate and the PNG's
// scanline un-filtering) and the RGBA bytes swapped to the FColor order PixelsToTexture2D takes.
struct InflateJob {
    const std::vector<uint8_t>* png = nullptr;
    coop::object_content::formats::png_decode::Image rgba;
    std::vector<uint8_t> bgra;
    const char* why = "";
    double msInflate = 0.0;
    double msSwap = 0.0;
    bool ok = false;
};

void InflateWork(InflateJob* j) {
    const double t0 = NowSec();
    namespace PD = coop::object_content::formats::png_decode;
    const PD::Refusal refused = PD::Decode(j->png->data(), j->png->size(), j->rgba);
    j->ok = refused == PD::Refusal::None;
    if (!j->ok) j->why = PD::RefusalName(refused);
    const double t1 = NowSec();
    if (j->ok) {
        j->bgra.resize(j->rgba.rgba.size());
        for (size_t i = 0; i + 3 < j->bgra.size(); i += 4) {
            j->bgra[i] = j->rgba.rgba[i + 2];
            j->bgra[i + 1] = j->rgba.rgba[i + 1];
            j->bgra[i + 2] = j->rgba.rgba[i];
            j->bgra[i + 3] = j->rgba.rgba[i + 3];
        }
    }
    const double t2 = NowSec();
    j->msInflate = (t1 - t0) * 1000.0;
    j->msSwap = (t2 - t1) * 1000.0;
}

bool g_rawtexMeasured = false;   // the first source's 1024 px miniz PNG has been through the raw-texture leg

// The first source's 1024 px miniz PNG inflated on a worker, then made a texture by LowEntry's PixelsToTexture2D on the game
// thread: `cp.rawtex.{source, ms_inflate, ms_rawtex, dims}`.
void RawTexLeg(int src, const std::vector<uint8_t>& png) {
    g_rawtexMeasured = true;
    InflateJob job;
    job.png = &png;
    {
        std::thread worker(InflateWork, &job);
        worker.join();
    }
    if (!job.ok) {
        Skipped("cp.rawtex.ms_inflate", job.why);
        Skipped("cp.rawtex.ms_rawtex", "the miniz PNG did not inflate, so there are no pixels to make a texture from");
        Skipped("cp.rawtex.dims", "no texture was made");
        return;
    }
    Fact("cp.rawtex.source", "source %d, the 1024 px miniz PNG, %dx%d", src, job.rgba.width, job.rgba.height);
    Fact("cp.rawtex.ms_inflate", "%.1f (miniz inflate and PNG un-filtering on a worker; the RGBA to BGRA swap %.1f ms more)",
         job.msInflate, job.msSwap);
    const char* why = "";
    const double t0 = NowSec();
    void* const tex = ue_wrap::whiteboard_draw::PixelsToTexture(job.bgra.data(), job.rgba.width, job.rgba.height, &why);
    const double t1 = NowSec();
    if (!tex) {
        Skipped("cp.rawtex.ms_rawtex", why);
        Skipped("cp.rawtex.dims", "no texture was made");
        return;
    }
    Fact("cp.rawtex.ms_rawtex", "%.1f (LowEntry PixelsToTexture2D, game thread, %zu bytes of FColor)", (t1 - t0) * 1000.0,
         job.bgra.size());
    int32_t dw = 0, dh = 0;
    std::string how;
    if (TextureSize(tex, dw, dh, how)) Fact("cp.rawtex.dims", "%dx%d (%s; %s)", dw, dh, how.c_str(), dw == job.rgba.width && dh == job.rgba.height ? "as inflated" : "NOT as inflated");
    else Skipped("cp.rawtex.dims", "no size accessor resolved on the made texture");
}

}  // namespace

bool RawTexMeasured() { return g_rawtexMeasured; }

void RawLeg(void* world, int src, void* tex, int32_t srcW, int32_t srcH, int32_t side, size_t lowBytes) {
    char key[64];
    auto K = [&](const char* tail) {
        std::snprintf(key, sizeof(key), "cp.src%d.S%d.%s", src, side, tail);
        return key;
    };
    int32_t w = 0, h = 0;
    TargetSize(srcW, srcH, side, w, h);
    void* const rt = WB::CreateTarget(world, w, h);
    if (!rt || WB::DrawTexture(world, rt, tex, w, h) != WB::DrawResult::Drawn) {
        Skipped(K("ms_readback"), "the target or the draw did not run");
        return;
    }
    WB::FlushRenderThread();
    std::vector<uint8_t> px;
    int32_t pw = 0, ph = 0;
    const char* why = "";
    const double r0 = NowSec();
    const bool read = WB::ReadTargetPixels(rt, px, pw, ph, &why);
    const double r1 = NowSec();
    if (!read) {
        Skipped(K("ms_readback"), why);
        return;
    }
    if (px.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        char buf[120];
        std::snprintf(buf, sizeof(buf), "the readback is %zu bytes (the call says %dx%d), not %dx%d FColor", px.size(), pw, ph, w, h);
        Skipped(K("ms_readback"), buf);
        return;
    }
    Fact(K("ms_readback"), "%.1f (LowEntry TextureRenderTarget2DToPixels, %zu bytes of FColor, the render thread flushed before)",
         (r1 - r0) * 1000.0, px.size());

    Job job;
    job.bgra = &px;
    job.w = w;
    job.h = h;
    const double w0 = NowSec();
    {
        std::thread worker(Work, &job);
        worker.join();
    }
    const double w1 = NowSec();
    if (!job.ok) {
        Skipped(K("ms_miniz"), "miniz returned no PNG");
        return;
    }
    Fact(K("ms_swizzle"), "%.1f (B,G,R,A to R,G,B,A, on the worker)", job.msSwizzle);
    Fact(K("ms_miniz"), "%.1f (tdefl_write_image_to_png_file_in_memory on the worker)", job.msMiniz);
    Fact(K("ms_miniz_wall"), "%.1f (the game thread's wait around the thread's whole life)", (w1 - w0) * 1000.0);
    Fact(K("miniz_bytes"), "%zu", job.png.size());
    Fact(K("miniz_walk"), "%s", WalkAnswer(job.png.data(), job.png.size(), w, h));
    if (lowBytes > 0) Fact(K("miniz_vs_lowentry"), "%.2f (%zu against LowEntry's %zu)", static_cast<double>(job.png.size()) / lowBytes, job.png.size(), lowBytes);
    else Skipped(K("miniz_vs_lowentry"), "LowEntry's encode of this size did not run");
    if (side == 1024 && !g_rawtexMeasured) RawTexLeg(src, job.png);

    const double d0 = NowSec();
    void* const decoded = WB::DecodeImage(job.png.data(), job.png.size());
    const double d1 = NowSec();
    if (!decoded) {
        Skipped(K("ms_decode"), "BytesToImage returned no texture for the miniz PNG");
        return;
    }
    Fact(K("ms_decode"), "%.1f (LowEntry BytesToImage of the miniz PNG, game thread)", (d1 - d0) * 1000.0);
    int32_t dw = 0, dh = 0;
    std::string how;
    if (TextureSize(decoded, dw, dh, how)) Fact(K("decode_dims"), "%dx%d (%s)", dw, dh, dw == w && dh == h ? "as encoded" : "NOT as encoded");
    else Skipped(K("decode_dims"), "no size accessor resolved");
}

}  // namespace coop::dev::custompic_measure::detail
