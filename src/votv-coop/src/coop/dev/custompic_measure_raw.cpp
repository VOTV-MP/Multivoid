// coop/dev/custompic_measure_raw.cpp -- the custom-picture measure drill's raw leg: what moving the PNG encode off the game
// thread would cost, and what a client pays to decode the result.
//
// A source is drawn into a fresh render target and the render thread flushed. The game thread then reads the target's pixels
// alone (`ue_wrap::whiteboard_draw::ReadTargetRaw`, KismetRenderingLibrary::ReadRenderTargetRaw, the call the whiteboard
// measure drill's pixel readback makes), timed apart from any encode. A worker thread swaps the FColor bytes (B, G, R, A) to
// RGBA and encodes them with miniz's `tdefl_write_image_to_png_file_in_memory` (vendored miniz, deflate level 6, four
// channels): miniz writes the signature, IHDR, one IDAT and IEND, which is the layout the strict walk allows. The worker is a
// std::thread of the drill's own, started and joined per encode: the tree's one worker (the bulk transfer's) is private to
// the session's bulk hub and takes only typed receive and send jobs. The game thread joins it in the drill only, and the
// time inside the thread is said apart from the game thread's wall time around the thread's whole life. The PNG is walked
// by the whiteboard lane's strict walk, compared in bytes with LowEntry's encode of the same size, and decoded by LowEntry's
// BytesToImage on the game thread as a client would.

#include "custompic_measure_detail.h"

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

}  // namespace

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
    const double r0 = NowSec();
    const bool read = WB::ReadTargetRaw(world, rt, px);
    const double r1 = NowSec();
    if (!read || px.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        Skipped(K("ms_readback"), read ? "the readback is not w*h pixels" : "ReadRenderTargetRaw did not run");
        return;
    }
    Fact(K("ms_readback"), "%.1f (ReadRenderTargetRaw, %zu bytes of FColor, the render thread flushed before)", (r1 - r0) * 1000.0,
         px.size());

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
