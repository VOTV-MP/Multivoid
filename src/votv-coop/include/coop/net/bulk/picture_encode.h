// coop/net/bulk/picture_encode.h -- the bulk worker's ENCODE job: a picture the host read from a texture as raw pixels is
// made the PNG that crosses to clients, and the id that names it.
//
// The pixels come in as the readback gives them (FColor: B, G, R, A in memory, width * height * 4 bytes, the long side at
// most 1024). The readback answers every pixel opaque, so a job may carry its alpha as a colour mask beside the picture
// (`maskBeside`): the job folds it into the alpha first. It swaps the pixels to RGBA, then makes a PNG with miniz (the layout
// the strict walk allows: IHDR, one IDAT, IEND) and steps down through the long sides {1024, 768, 512} -- an alpha-weighted
// box-filter downscale of the pixels it already holds, never a second read -- until the PNG fits `maxBytes`; a picture whose
// long side is already under a step starts at its own size.
// The PNG's SHA-256 is its id. A 512 x 512 RGBA picture is at most about 1.05 MB, so the ladder always ends by 512 under the
// default budget. Pure: no engine object, any thread. The worker runs it only when no receive or send job waits, and
// gives the thread up between ladder steps when one arrives (ProcessEncodeSteps).

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::net::bulk {

// The largest PNG the host sends: a PictureId's announced size and a stream's bound are held to it.
inline constexpr size_t kEncodeMaxBytes = 1900000;
// The long sides the step-down passes through, largest first; also the largest side an encode takes.
inline constexpr int32_t kEncodeSides[] = {1024, 768, 512};

struct EncodeJob {
    uint64_t tag = 0;        // the submitter's own: it comes back on the result
    Bytes    pixels;         // FColor, B G R A, width * height * 4 bytes (twice that with `maskBeside`)
    int32_t  width = 0;
    int32_t  height = 0;
    size_t   maxBytes = kEncodeMaxBytes;
    // `pixels` hold 2 * width x height: the picture in the left half and in the right half white times one minus its alpha, stored
    // with the sRGB curve (the green channel is read). The first run folds that half into the alpha, rows compacted to width x
    // height. The colour stays as drawn at every alpha: a material that reads no alpha shows it.
    bool     maskBeside = false;
    // The state a yielded run leaves, for the next run to take up: `pixels` already hold width x height of R, G, B, A and `step`
    // is the next ladder step to try. A job nobody has run is {false, 0}.
    bool     swapped = false;
    size_t   step = 0;
};

struct EncodeResult {
    enum class End : uint8_t {
        Encoded,    // `png` fits `maxBytes`; `width`, `height` and `sha256` are its
        BadInput,   // a side of 0, over 1024, or pixels that are not width * height * 4 bytes (twice that with a mask beside)
        TooBig,     // no step of the ladder fits `maxBytes` (cannot happen under the default budget)
        Stopped,    // the worker was stopping
        Failed,     // an allocation or the hash failed
        Yielded,    // not finished: the job holds its state and runs again where it left off (ProcessEncodeSteps only)
    };
    uint64_t tag = 0;
    End      end = End::Failed;
    int32_t  width = 0;
    int32_t  height = 0;
    BytesPtr png;
    uint8_t  sha256[32] = {};
    bool Ok() const { return end == End::Encoded; }
};

// A box filter over RGBA pixels: `out` takes dw x dh pixels, each the mean per channel of the source pixels whose span it
// covers. Both sizes are at least 1 and dw <= sw, dh <= sh.
void BoxDownscale(const uint8_t* src, int32_t sw, int32_t sh, int32_t dw, int32_t dh, Bytes& out);
// The same over the pixels of a picture whose alpha is what it shows: each output's colour is the mean of the source colours
// weighted by their alpha (the plain mean when the alphas sum to 0), its alpha the plain mean. A fully opaque picture gives
// BoxDownscale's bytes. The 32-bit sums hold up to 65921 source pixels per output pixel.
void BoxDownscaleByAlpha(const uint8_t* src, int32_t sw, int32_t sh, int32_t dw, int32_t dh, Bytes& out);

// The job's work, as a pure function so the worker and the selftest run the same code. `stopping` (the worker's flag) is read
// before the swap and between size steps. Catches every exception. Runs to the end.
EncodeResult ProcessEncode(EncodeJob job, const std::atomic<bool>* stopping = nullptr);

// The same work in steps: after a PNG that is over the budget, and before the next downscale, `yieldNow` is asked whether another
// job waits; when it says yes the run returns End::Yielded with the job's state kept in `job`, and the next call with the same
// `job` carries on. The finished result is byte-identical to ProcessEncode's, however often it yielded.
using YieldFn = std::function<bool()>;
EncodeResult ProcessEncodeSteps(EncodeJob& job, const std::atomic<bool>* stopping, const YieldFn& yieldNow);

}  // namespace coop::net::bulk
