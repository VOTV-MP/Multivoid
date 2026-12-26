// coop/skin_convert/skin_resample.cpp -- see skin_resample.h. Two passes, along then down, a pass only where the side
// changes. A pixel's weights are the filter at the source pixels' centres round its own centre, normalised, and held as
// whole numbers of 22 bits, so every PC gives the same bytes.

#include "skin_resample.h"

#include "skin_math.h"

#include <algorithm>
#include <cmath>

namespace coop::skin_convert {

namespace {

constexpr int kBits = 22;
constexpr double kPi = 3.14159265358979323846;
constexpr double kSupport = 3.0;

double Sinc(double x) {
    if (x == 0.0) return 1.0;
    x *= kPi;
    double sine = 0, cosine = 0;
    SinCos(x, sine, cosine);
    return sine / x;
}

double Lanczos(double x) { return x >= -kSupport && x < kSupport ? Sinc(x) * Sinc(x / kSupport) : 0.0; }

// For every pixel of the smaller side: the first source pixel, how many, and their weights.
struct Weights {
    uint32_t stride = 0;
    std::vector<uint32_t> first, count;
    std::vector<int32_t> values;   // `stride` a pixel
};

Weights WeightsFor(uint32_t from, uint32_t to) {
    Weights out;
    const double scale = static_cast<double>(from) / to;
    const double widened = std::max(scale, 1.0);
    const double support = kSupport * widened;
    out.stride = static_cast<uint32_t>(std::ceil(support)) * 2 + 1;
    out.first.resize(to);
    out.count.resize(to);
    out.values.assign(static_cast<size_t>(to) * out.stride, 0);
    std::vector<double> row(out.stride);
    for (uint32_t x = 0; x < to; ++x) {
        const double centre = (x + 0.5) * scale;
        const double inverse = 1.0 / widened;
        const int low = std::max(static_cast<int>(centre - support + 0.5), 0);
        const int high = std::min(static_cast<int>(centre + support + 0.5), static_cast<int>(from));
        const uint32_t n = static_cast<uint32_t>(std::max(high - low, 0));
        double total = 0;
        for (uint32_t i = 0; i < n; ++i) {
            row[i] = Lanczos((static_cast<int>(i) + low - centre + 0.5) * inverse);
            total += row[i];
        }
        for (uint32_t i = 0; i < n; ++i) {
            const double w = total != 0 ? row[i] / total : row[i];
            out.values[static_cast<size_t>(x) * out.stride + i] =
                static_cast<int32_t>(w < 0 ? -0.5 + w * (1 << kBits) : 0.5 + w * (1 << kBits));
        }
        out.first[x] = static_cast<uint32_t>(low);
        out.count[x] = n;
    }
    return out;
}

uint8_t Byte(int32_t sum) { return static_cast<uint8_t>(std::clamp(sum >> kBits, 0, 255)); }

// One pass: `lines` rows of the source, each `from` pixels, `step` bytes apart along a line and `pitch` bytes from line
// to line; the result is written the same way into `out`.
bool Pass(const uint8_t* src, size_t srcStep, size_t srcPitch, uint32_t lines, const Weights& weights, uint8_t* out,
          size_t outStep, size_t outPitch, const std::atomic<bool>* cancel) {
    const uint32_t to = static_cast<uint32_t>(weights.first.size());
    for (uint32_t line = 0; line < lines; ++line) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return false;
        const uint8_t* const in = src + line * srcPitch;
        uint8_t* const into = out + line * outPitch;
        for (uint32_t x = 0; x < to; ++x) {
            const int32_t* const w = &weights.values[static_cast<size_t>(x) * weights.stride];
            int32_t sum[3] = {1 << (kBits - 1), 1 << (kBits - 1), 1 << (kBits - 1)};
            for (uint32_t i = 0; i < weights.count[x]; ++i) {
                const uint8_t* const p = in + (weights.first[x] + i) * srcStep;
                for (int k = 0; k < 3; ++k) sum[k] += p[k] * w[i];
            }
            for (int k = 0; k < 3; ++k) into[x * outStep + k] = Byte(sum[k]);
        }
    }
    return true;
}

}  // namespace

bool Resample(const std::vector<uint8_t>& rgb, uint32_t width, uint32_t height, uint32_t toWidth, uint32_t toHeight,
              const std::atomic<bool>* cancel, std::vector<uint8_t>& out) {
    std::vector<uint8_t> narrowed;
    const std::vector<uint8_t>* source = &rgb;
    if (toWidth != width) {
        narrowed.resize(static_cast<size_t>(toWidth) * height * 3);
        if (!Pass(rgb.data(), 3, static_cast<size_t>(width) * 3, height, WeightsFor(width, toWidth), narrowed.data(), 3,
                  static_cast<size_t>(toWidth) * 3, cancel))
            return false;
        source = &narrowed;
    }
    if (toHeight == height) {
        out = *source;
        return true;
    }
    out.resize(static_cast<size_t>(toWidth) * toHeight * 3);
    // Down the columns: a column is a line whose pixels lie a row apart.
    const size_t pitch = static_cast<size_t>(toWidth) * 3;
    return Pass(source->data(), pitch, 3, toWidth, WeightsFor(height, toHeight), out.data(), pitch, 3, cancel);
}

}  // namespace coop::skin_convert
