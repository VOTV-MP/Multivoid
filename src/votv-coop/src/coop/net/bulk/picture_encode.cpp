// coop/net/bulk/picture_encode.cpp -- see coop/net/bulk/picture_encode.h.

#include "coop/net/bulk/picture_encode.h"

#include "../identity_crypto.h"  // co-located with the net library's hashing: the one SHA-256 the mod uses
#include "ue_wrap/core/log.h"

#include "miniz.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <memory>
#include <utility>

namespace coop::net::bulk {
namespace {

constexpr size_t kChannels = 4;

// The size of `w` x `h` with its long side at `side`, the short side rounded and at least 1.
void FitSide(int32_t w, int32_t h, int32_t side, int32_t& outW, int32_t& outH) {
    if (w >= h) {
        outW = side;
        outH = std::max<int32_t>(1, static_cast<int32_t>((static_cast<int64_t>(h) * side + w / 2) / w));
    } else {
        outH = side;
        outW = std::max<int32_t>(1, static_cast<int32_t>((static_cast<int64_t>(w) * side + h / 2) / h));
    }
}

// A box filter: each destination pixel is the mean, per channel, of the source pixels whose span it covers (spans of one or
// more pixels; the source is read once, the destination written once).
void BoxDownscale(const uint8_t* src, int32_t sw, int32_t sh, int32_t dw, int32_t dh, Bytes& out) {
    out.resize(static_cast<size_t>(dw) * dh * kChannels);
    for (int32_t y = 0; y < dh; ++y) {
        const int32_t y0 = static_cast<int32_t>(static_cast<int64_t>(y) * sh / dh);
        const int32_t y1 = std::min<int32_t>(sh, std::max<int32_t>(y0 + 1, static_cast<int32_t>(static_cast<int64_t>(y + 1) * sh / dh)));
        for (int32_t x = 0; x < dw; ++x) {
            const int32_t x0 = static_cast<int32_t>(static_cast<int64_t>(x) * sw / dw);
            const int32_t x1 = std::min<int32_t>(sw, std::max<int32_t>(x0 + 1, static_cast<int32_t>(static_cast<int64_t>(x + 1) * sw / dw)));
            uint32_t sum[kChannels] = {0, 0, 0, 0};
            for (int32_t sy = y0; sy < y1; ++sy) {
                const uint8_t* p = src + (static_cast<size_t>(sy) * sw + x0) * kChannels;
                for (int32_t sx = x0; sx < x1; ++sx, p += kChannels)
                    for (size_t c = 0; c < kChannels; ++c) sum[c] += p[c];
            }
            const uint32_t n = static_cast<uint32_t>(y1 - y0) * static_cast<uint32_t>(x1 - x0);
            uint8_t* const d = out.data() + (static_cast<size_t>(y) * dw + x) * kChannels;
            for (size_t c = 0; c < kChannels; ++c) d[c] = static_cast<uint8_t>((sum[c] + n / 2) / n);
        }
    }
}

// miniz's PNG of RGBA pixels; empty when it made none.
Bytes MakePng(const uint8_t* rgba, int32_t w, int32_t h) {
    size_t len = 0;
    void* const png = tdefl_write_image_to_png_file_in_memory(rgba, w, h, static_cast<int>(kChannels), &len);
    Bytes out;
    if (png && len > 0) out.assign(static_cast<const uint8_t*>(png), static_cast<const uint8_t*>(png) + len);
    if (png) mz_free(png);
    return out;
}

}  // namespace

EncodeResult ProcessEncode(EncodeJob job, const std::atomic<bool>* stopping) {
    return ProcessEncodeSteps(job, stopping, YieldFn());
}

EncodeResult ProcessEncodeSteps(EncodeJob& job, const std::atomic<bool>* stopping, const YieldFn& yieldNow) {
    EncodeResult out;
    out.tag = job.tag;
    const auto halted = [stopping] { return stopping && stopping->load(std::memory_order_relaxed); };
    try {
        const int32_t w = job.width, h = job.height;
        if (w < 1 || h < 1 || w > kEncodeSides[0] || h > kEncodeSides[0] ||
            job.pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * kChannels) {
            out.end = EncodeResult::End::BadInput;
            return out;
        }
        if (halted()) {
            out.end = EncodeResult::End::Stopped;
            return out;
        }
        // The readback's B, G, R, A to the R, G, B, A the PNG holds, in place and once: a run that carries on finds them swapped.
        Bytes& rgba = job.pixels;
        if (!job.swapped) {
            for (size_t i = 0; i < rgba.size(); i += kChannels) std::swap(rgba[i], rgba[i + 2]);
            job.swapped = true;
        }
        // The sizes tried: the picture's own long side, then every step of the ladder under it.
        const int32_t longSide = std::max(w, h);
        int32_t sides[1 + sizeof(kEncodeSides) / sizeof(kEncodeSides[0])];
        size_t count = 0;
        sides[count++] = longSide;
        for (const int32_t s : kEncodeSides)
            if (s < longSide) sides[count++] = s;
        Bytes scaled;
        for (size_t i = job.step; i < count; ++i) {
            if (halted()) {
                out.end = EncodeResult::End::Stopped;
                return out;
            }
            int32_t sw = w, sh = h;
            const uint8_t* pixels = rgba.data();
            if (sides[i] != longSide) {
                FitSide(w, h, sides[i], sw, sh);
                BoxDownscale(rgba.data(), w, h, sw, sh, scaled);
                pixels = scaled.data();
            }
            Bytes png = MakePng(pixels, sw, sh);
            if (png.empty()) {
                out.end = EncodeResult::End::Failed;
                return out;
            }
            if (png.size() > job.maxBytes) {
                job.step = i + 1;
                if (job.step < count && yieldNow && yieldNow()) {
                    out.end = EncodeResult::End::Yielded;
                    return out;
                }
                continue;
            }
            if (halted()) {
                out.end = EncodeResult::End::Stopped;
                return out;
            }
            if (!identity_crypto::Sha256(png.data(), png.size(), out.sha256)) {
                out.end = EncodeResult::End::Failed;
                return out;
            }
            out.width = sw;
            out.height = sh;
            out.png = std::make_shared<const Bytes>(std::move(png));
            out.end = EncodeResult::End::Encoded;
            return out;
        }
        out.end = EncodeResult::End::TooBig;
    } catch (const std::exception& e) {
        UE_LOGE("bulk: an encode job threw (%s)", e.what());
        out = EncodeResult{};
        out.tag = job.tag;
        out.end = EncodeResult::End::Failed;
    } catch (...) {
        UE_LOGE("bulk: an encode job threw");
        out = EncodeResult{};
        out.tag = job.tag;
        out.end = EncodeResult::End::Failed;
    }
    return out;
}

}  // namespace coop::net::bulk
