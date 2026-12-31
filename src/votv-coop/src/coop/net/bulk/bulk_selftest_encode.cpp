// coop/net/bulk/bulk_selftest_encode.cpp -- the encode job's part of the bulk transfer's boot selftest: the PNG and its id the
// job makes, the mask beside a picture and the alpha-weighted downscale, the step-down through the long sides, the refusals, a
// stop, and where the worker runs the job (only when no receive or send job waits). The instruments are bulk_selftest_rig.h.

#include "bulk_selftest_rig.h"  // co-located: the instruments

#include "../identity_crypto.h"  // co-located with the net library's hashing

#include "coop/net/bulk/picture_encode.h"

#include <atomic>

namespace coop::net::bulk::selftest {
namespace {

// FColor pixels (B, G, R, A) of `w` x `h`, every byte a xorshift draw under `mask`: mask 0xFF is noise that does not compress.
Bytes Noise(int32_t w, int32_t h, uint32_t seed, uint8_t mask) {
    Bytes px(static_cast<size_t>(w) * h * 4);
    uint32_t s = seed ? seed : 1;
    for (uint8_t& b : px) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        b = static_cast<uint8_t>(s & mask);
    }
    return px;
}

Bytes Flat(int32_t w, int32_t h) {
    Bytes px(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < px.size(); i += 4) {
        px[i] = 0x20;
        px[i + 1] = 0x40;
        px[i + 2] = 0x80;
        px[i + 3] = 0xFF;
    }
    return px;
}

// Each row one colour of its own: it compresses small, and a taller picture costs more bytes than a shorter one.
Bytes Rows(int32_t w, int32_t h) {
    Bytes px(static_cast<size_t>(w) * h * 4);
    uint32_t s = 7;
    for (int32_t y = 0; y < h; ++y) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        for (int32_t x = 0; x < w; ++x) {
            uint8_t* const p = px.data() + (static_cast<size_t>(y) * w + x) * 4;
            p[0] = static_cast<uint8_t>(s);
            p[1] = static_cast<uint8_t>(s >> 8);
            p[2] = static_cast<uint8_t>(s >> 16);
            p[3] = 0xFF;
        }
    }
    return px;
}

EncodeJob JobOf(Bytes px, int32_t w, int32_t h, uint64_t tag) {
    EncodeJob job;
    job.tag = tag;
    job.pixels = std::move(px);
    job.width = w;
    job.height = h;
    return job;
}

// The mask green of each texel of the 4 x 2 picture: 255 and 0, and the sRGB bytes of alphas 64, 128 and 192 (224, 187, 136).
constexpr uint8_t kMaskGreen[8] = {255, 0, 224, 187, 136, 0, 255, 0};
constexpr int kMaskAlpha[8] = {0, 255, 64, 128, 192, 255, 0, 255};

// A 4 x 2 picture with its mask beside it, as the readback gives the pair: 8 x 2 FColor pixels.
Bytes Masked4x2() {
    Bytes px(8 * 2 * 4, 0xFF);
    for (size_t i = 0; i < 8; ++i) {
        uint8_t* const picture = px.data() + (i / 4 * 8 + i % 4) * 4;
        picture[0] = static_cast<uint8_t>(10 + i);    // B
        picture[1] = static_cast<uint8_t>(100 + i);   // G
        picture[2] = static_cast<uint8_t>(200 + i);   // R
        uint8_t* const mask = picture + 4 * 4;
        mask[0] = mask[1] = mask[2] = kMaskGreen[i];
    }
    return px;
}

// The folded pixels of Masked4x2: R, G, B of every texel as drawn, whatever its alpha, and the alpha within 1.
bool FoldedRight(const Bytes& rgba) {
    if (rgba.size() != 4 * 2 * 4) return false;
    for (size_t i = 0; i < 8; ++i) {
        const uint8_t* const p = rgba.data() + i * 4;
        const int off = p[3] - kMaskAlpha[i];
        if (off < -1 || off > 1 || ((kMaskAlpha[i] == 0 || kMaskAlpha[i] == 255) && off != 0)) return false;
        if (p[0] != 200 + i || p[1] != 100 + i || p[2] != 10 + i) return false;
    }
    return true;
}

void TestMask(Checker& check) {
    using End = EncodeResult::End;
    EncodeJob job = JobOf(Masked4x2(), 4, 2, 24);
    job.maskBeside = true;
    const EncodeResult masked = ProcessEncodeSteps(job, nullptr, YieldFn());
    check(masked.Ok() && masked.width == 4 && masked.height == 2 && FoldedRight(job.pixels),
          "a mask beside the picture becomes its alpha, and the colour stays as drawn, at alpha 0 too");
    job.step = 0;   // the state a yielded run leaves: folded and swapped
    const EncodeResult again = ProcessEncodeSteps(job, nullptr, YieldFn());
    check(again.Ok() && std::memcmp(again.sha256, masked.sha256, 32) == 0 && FoldedRight(job.pixels),
          "a run that carries on folds no second time and makes the same bytes");
    EncodeJob single = JobOf(Flat(4, 2), 4, 2, 25);
    single.maskBeside = true;
    check(ProcessEncode(single).end == End::BadInput, "a job with a mask beside whose buffer is not twice the picture is refused");

    // Half opaque red, half see-through green: the see-through half's colour weighs nothing.
    const Bytes two = {255, 0, 0, 255, 0, 255, 0, 0};
    Bytes one;
    BoxDownscaleByAlpha(two.data(), 2, 1, 1, 1, one);
    check(one == Bytes({255, 0, 0, 128}), "a downscale of opaque red and see-through green is red at alpha 128");
    const Bytes unseen = {10, 20, 30, 0, 30, 40, 50, 0};
    BoxDownscaleByAlpha(unseen.data(), 2, 1, 1, 1, one);
    check(one == Bytes({20, 30, 40, 0}), "a downscale of an all see-through block keeps its mean colour");
    Bytes opaque = Noise(31, 17, 9, 0xFF);
    for (size_t i = 3; i < opaque.size(); i += 4) opaque[i] = 0xFF;
    Bytes plain, weighted;
    BoxDownscale(opaque.data(), 31, 17, 11, 6, plain);
    BoxDownscaleByAlpha(opaque.data(), 31, 17, 11, 6, weighted);
    check(plain == weighted, "a fully opaque picture downscales to the plain mean's bytes");
}

bool HasPngSignature(const EncodeResult& r) {
    static const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return r.png && r.png->size() > 8 && std::memcmp(r.png->data(), kSig, 8) == 0;
}

}  // namespace

void TestEncode(Checker& check) {
    using End = EncodeResult::End;

    const EncodeResult noise = ProcessEncode(JobOf(Noise(512, 512, 5, 0xFF), 512, 512, 11));
    check(noise.Ok() && noise.tag == 11 && noise.width == 512 && noise.height == 512 && HasPngSignature(noise) &&
              noise.png->size() <= kEncodeMaxBytes,
          "a 512 x 512 picture of noise fits the budget at its own size and is a PNG");
    uint8_t digest[32] = {};
    check(noise.png && identity_crypto::Sha256(noise.png->data(), noise.png->size(), digest) &&
              std::memcmp(digest, noise.sha256, 32) == 0,
          "the result's id is the SHA-256 of the PNG's bytes");

    const EncodeResult flat = ProcessEncode(JobOf(Flat(1024, 1024), 1024, 1024, 12));
    check(flat.Ok() && flat.width == 1024 && flat.height == 1024, "a flat 1024 x 1024 picture stays 1024");
    const EncodeResult wide = ProcessEncode(JobOf(Flat(600, 300), 600, 300, 13));
    check(wide.Ok() && wide.width == 600 && wide.height == 300, "a picture under the ladder keeps its own size and shape");

    // The step-down: the same picture, held one byte under its 1024 size, comes out smaller.
    const EncodeResult tall = ProcessEncode(JobOf(Rows(1024, 1024), 1024, 1024, 14));
    EncodeJob tight = JobOf(Rows(1024, 1024), 1024, 1024, 15);
    tight.maxBytes = tall.png ? tall.png->size() - 1 : 0;
    const EncodeResult down = ProcessEncode(tight);
    check(tall.Ok() && tall.width == 1024 && down.Ok() && down.width < 1024 && down.png && down.png->size() <= tight.maxBytes,
          "a picture whose 1024 PNG is over the budget steps down to a smaller size that fits");

    // A yield at every step leaves the result byte for byte what the run to the end made.
    EncodeJob stepped = JobOf(Rows(1024, 1024), 1024, 1024, 15);
    stepped.maxBytes = tight.maxBytes;
    const YieldFn always = [] { return true; };
    int yields = 0;
    EncodeResult piecewise = ProcessEncodeSteps(stepped, nullptr, always);
    while (piecewise.end == End::Yielded && yields < 8) {
        ++yields;
        piecewise = ProcessEncodeSteps(stepped, nullptr, always);
    }
    check(yields >= 1 && piecewise.Ok() && piecewise.width == down.width && piecewise.height == down.height && piecewise.png && down.png &&
              *piecewise.png == *down.png && std::memcmp(piecewise.sha256, down.sha256, 32) == 0,
          "an encode yielded at every ladder step ends with the bytes and the id of the one that ran straight through");
    EncodeJob fits = JobOf(Flat(64, 64), 64, 64, 23);
    check(ProcessEncodeSteps(fits, nullptr, always).Ok(), "a job whose first size fits has nothing to yield at");

    EncodeJob nothing = JobOf(Flat(64, 64), 64, 64, 16);
    nothing.maxBytes = 1;
    const EncodeResult none = ProcessEncode(nothing);
    check(none.end == End::TooBig && !none.png, "a budget no size fits ends as too big and carries no PNG");

    TestMask(check);

    check(ProcessEncode(JobOf(Bytes(), 0, 0, 17)).end == End::BadInput, "a size of 0 is refused");
    check(ProcessEncode(JobOf(Flat(1025, 4), 1025, 4, 18)).end == End::BadInput, "a side over 1024 is refused");
    check(ProcessEncode(JobOf(Flat(4, 4), 5, 4, 19)).end == End::BadInput, "pixels that are not width x height x 4 bytes are refused");
    std::atomic<bool> stopping{true};
    check(ProcessEncode(JobOf(Flat(64, 64), 64, 64, 20), &stopping).end == End::Stopped, "a job met by a stop ends stopped");

    // Where the worker runs it: after every receive and send job, counted in Pending, its result taken by the game thread.
    BulkWorker worker;
    bool sendRan = false;
    SendJob send;
    send.raw = Share(Pattern(16, 3));
    send.done = [&sendRan](SendOutcome&&) { sendRan = true; };
    worker.SubmitEncode(JobOf(Flat(64, 64), 64, 64, 21));
    worker.SubmitSend(std::move(send));
    check(worker.Pending() == 2, "a queued encode and a queued send are both pending");
    EncodeResult taken;
    check(worker.RunOne() && sendRan && !worker.TakeEncoded(taken), "the send runs first and the encode waits for it");
    check(worker.Pending() == 1, "the encode is still pending after the send");
    check(worker.RunOne() && worker.Pending() == 0, "the encode runs once nothing else waits");
    check(worker.TakeEncoded(taken) && taken.tag == 21 && taken.Ok() && !worker.TakeEncoded(taken),
          "its result is taken once, with the tag it was submitted under");
    check(!worker.RunOne(), "nothing is left to run");

    worker.SubmitEncode(JobOf(Flat(64, 64), 64, 64, 22));
    worker.Stop();
    check(worker.Pending() == 0 && !worker.TakeEncoded(taken) && !worker.RunOne(), "a stop destroys a queued encode unrun");
}

}  // namespace coop::net::bulk::selftest
