// coop/net/bulk/picture_encode.h -- the bulk worker's ENCODE job: a picture the host read from a texture as raw pixels is
// made the PNG that crosses to clients, and the id that names it.
//
// The pixels come in as the readback gives them (FColor: B, G, R, A in memory, width * height * 4 bytes, the long side at
// most 1024). The job swaps them to RGBA, then makes a PNG with miniz (the layout the strict walk allows: IHDR, one IDAT,
// IEND) and steps down through the long sides {1024, 768, 512} -- a box-filter downscale of the pixels it already holds, never
// a second read -- until the PNG fits `maxBytes`; a picture whose long side is already under a step starts at its own size.
// The PNG's SHA-256 is its id. A 512 x 512 RGBA picture is at most about 1.05 MB, so the ladder always ends by 512 under the
// default budget. Pure: no engine object, any thread. The worker runs it only when no receive or send job waits.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace coop::net::bulk {

// The largest PNG the host sends: a PictureId's announced size and a stream's bound are held to it.
inline constexpr size_t kEncodeMaxBytes = 1900000;
// The long sides the step-down passes through, largest first; also the largest side an encode takes.
inline constexpr int32_t kEncodeSides[] = {1024, 768, 512};

struct EncodeJob {
    uint64_t tag = 0;        // the submitter's own: it comes back on the result
    Bytes    pixels;         // FColor, B G R A, width * height * 4 bytes
    int32_t  width = 0;
    int32_t  height = 0;
    size_t   maxBytes = kEncodeMaxBytes;
};

struct EncodeResult {
    enum class End : uint8_t {
        Encoded,    // `png` fits `maxBytes`; `width`, `height` and `sha256` are its
        BadInput,   // a side of 0, over 1024, or pixels that are not width * height * 4 bytes
        TooBig,     // no step of the ladder fits `maxBytes` (cannot happen under the default budget)
        Stopped,    // the worker was stopping
        Failed,     // an allocation or the hash failed
    };
    uint64_t tag = 0;
    End      end = End::Failed;
    int32_t  width = 0;
    int32_t  height = 0;
    BytesPtr png;
    uint8_t  sha256[32] = {};
    bool Ok() const { return end == End::Encoded; }
};

// The job's work, as a pure function so the worker and the selftest run the same code. `stopping` (the worker's flag) is read
// before the swap and between size steps. Catches every exception.
EncodeResult ProcessEncode(const EncodeJob& job, const std::atomic<bool>* stopping = nullptr);

}  // namespace coop::net::bulk
