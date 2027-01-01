// coop/voice/echo_canceller.cpp -- see coop/voice/echo_canceller.h.

#include "coop/voice/echo_canceller.h"

#include "coop/voice/noise_suppressor.h"  // DenormalsAreZero
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

namespace coop::voice {
namespace {

using Cx = std::complex<float>;

constexpr int   kHop = 480;               // 10 ms: a block of everything here
constexpr int   kFft = 1024;
constexpr int   kBins = kFft / 2 + 1;
constexpr int   kParts = 20;              // the filter's length in blocks: 200 ms of room
constexpr int   kLags = 56;               // how far back an echo is looked for, in blocks
constexpr int   kLead = 2;                // blocks of the filter kept ahead of the loudest one
constexpr int   kHistory = kLags + kParts + 2;
constexpr float kPi = 3.14159265358979f;

// The Kalman filter.
constexpr float kWindow = static_cast<float>(kHop) / kFft;   // the share of a transform one block fills
constexpr float kStay = 0.9993f;          // the room from one block to the next: below 1, it may change
constexpr float kUnsure = 0.3f;           // what a part of the filter is unsure by before it learnt anything
constexpr int   kConstrained = 4;         // parts brought back to one block's length at each block, in turn

// The delay: the bins it is judged by (190 Hz to 6 kHz), and when it is believed.
constexpr int   kLagLow = 4, kLagHigh = 128;
constexpr float kLagKeep = 0.985f;        // about 0.7 s of memory
constexpr float kLagSure = 0.12f;         // the mean coherence that is an echo
constexpr int   kLagHold = 20;            // blocks a new delay must stay the best

// The reading of the reference ring.
using Ring = ue_wrap::game_mix_tap::Ring;
constexpr int      kCushion = 480;        // what the reading stays behind the writer, over the block it takes
constexpr int      kFillBlocks = 200;     // 2 s: over which the least fill is watched
constexpr int      kSilentBlocks = 50;    // the writer is taken for stopped after so long without a sample
constexpr int64_t  kLapFill = 44000;      // a fill over this: the writer is about to pass the reading, or has
constexpr uint64_t kResume = 960;         // and the reading goes on this far behind it

// The rest of the echo, per band.
constexpr int   kBands = 24;
constexpr float kFloor = 0.01f;           // -40 dB
constexpr float kOver = 3.0f;             // the echo is taken for this much more than measured
constexpr float kNow = 0.1f;              // 100 ms: over which what is left is measured
constexpr float kRise = 1.012f;           // how fast the least of it is forgotten, per block: 5 dB a second
constexpr float kFarRise = 1.03f;         // the same against the speakers: 13 dB a second
constexpr float kTail = 0.72f;            // how the room rings on past the filter, per block

// A radix-2 transform of kFft complex points, tables made once.
struct Fft {
    Cx  turn[kFft / 2];
    int order[kFft];
    Fft() {
        for (int i = 0; i < kFft / 2; ++i) turn[i] = std::polar(1.0f, -2.0f * kPi * i / kFft);
        order[0] = 0;
        for (int i = 1; i < kFft; ++i) order[i] = (order[i >> 1] >> 1) | ((i & 1) ? kFft >> 1 : 0);
    }
    void Run(Cx* x) const {
        for (int i = 0; i < kFft; ++i)
            if (i < order[i]) std::swap(x[i], x[order[i]]);
        for (int half = 1, step = kFft / 2; half < kFft; half <<= 1, step >>= 1)
            for (int at = 0; at < kFft; at += 2 * half)
                for (int k = 0; k < half; ++k) {
                    const Cx w = turn[k * step], b = x[at + half + k];
                    const Cx t(b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real());
                    x[at + half + k] = x[at + k] - t;
                    x[at + k] += t;
                }
    }
    // Two real signals at once, their spectra apart.
    void Pair(const float* a, const float* b, Cx* specA, Cx* specB, Cx* work) const {
        for (int i = 0; i < kFft; ++i) work[i] = Cx(a[i], b[i]);
        Run(work);
        for (int k = 0; k < kBins; ++k) {
            const Cx p = work[k], q = std::conj(work[(kFft - k) & (kFft - 1)]);
            specA[k] = 0.5f * (p + q);
            const Cx d = 0.5f * (p - q);
            specB[k] = Cx(d.imag(), -d.real());
        }
    }
    // And back.
    void PairBack(const Cx* specA, const Cx* specB, float* a, float* b, Cx* work) const {
        for (int k = 0; k < kFft; ++k) {
            const int m = k < kBins ? k : kFft - k;
            const Cx p = k < kBins ? specA[m] : std::conj(specA[m]), q = k < kBins ? specB[m] : std::conj(specB[m]);
            work[k] = Cx(p.real() - q.imag(), -(p.imag() + q.real()));   // conjugated: the forward transform then goes back
        }
        Run(work);
        for (int i = 0; i < kFft; ++i) {
            a[i] = work[i].real() / kFft;
            b[i] = -work[i].imag() / kFft;
        }
    }
};

float Power(const Cx& c) { return c.real() * c.real() + c.imag() * c.imag(); }

float Energy(const float* x, int n) {
    float e = 0.0f;
    for (int i = 0; i < n; ++i) e += x[i] * x[i];
    return e;
}

}  // namespace

struct EchoCanceller::State {
    Fft fft;
    Cx  work[kFft];

    // The reference ring, what it held at Start, and where it is read next.
    const Ring& tap;
    const uint64_t held;
    bool     moved = false;   // the reference has moved past `held`: from then on every frame is filtered
    uint64_t read;
    bool     flowing = false;
    int      starved = 0;
    int64_t  leastFill = INT64_MAX;
    int      fillBlocks = 0;

    // The last kFft samples of each side; the microphone's stands two blocks late, so the speakers' is never behind it.
    float farTime[2][kFft] = {};
    float micTime[kFft] = {};
    float micLate[2][kHop] = {};
    int   micLateAt = 0;

    // The speakers' spectra, newest at farAt.
    Cx  far[kHistory][2][kBins] = {};
    int farAt = 0;

    // The filter: per part and channel, its spectrum and how unsure it is.
    Cx    way[kParts][2][kBins] = {};
    float unsure[kParts][2][kBins] = {};
    float nearPower[kBins] = {};
    int   constrainAt = 0;
    float errKeep = 0.0f, micKeep = 0.0f;

    // The delay.
    Cx    cross[kLags][kLagHigh] = {};
    float farMean[kLags][kLagHigh] = {};
    float micMean[kLagHigh] = {};
    int   lag = -1;              // the echo's, in blocks
    int   start = 0;             // the first block the filter looks at
    int   candidate = -1, candidateHeld = 0;
    int   lagBlocks = 0;

    // The rest of the echo.
    int   bandOf[kBins] = {};
    float window[2 * kHop] = {};
    float outTime[2 * kHop] = {}, echoTime[2 * kHop] = {}, overlap[kHop] = {};
    float echoTail[kBands] = {}, outMean[kBands] = {}, echoMean[kBands] = {}, joint[kBands] = {}, joint2[kBands] = {};
    float outNow[kBands] = {}, echoNow[kBands] = {}, least[kBands] = {};
    float farTail[kBands] = {}, farNow[kBands] = {}, farLeast[kBands] = {};
    float gain[kBands] = {};

    bool Moved() {
        moved = moved || tap.written.load(std::memory_order_acquire) != held;
        return moved;
    }

    explicit State(const Ring& reference) : tap(reference), held(reference.written.load(std::memory_order_acquire)), read(held) {
        for (auto& part : unsure)
            for (auto& channel : part) std::fill(std::begin(channel), std::end(channel), kUnsure);
        for (int i = 0; i < 2 * kHop; ++i) window[i] = std::sin(kPi * (i + 0.5f) / (2 * kHop));
        // Bands evenly wide to the ear: narrow below, wide above.
        const auto bark = [](float hz) { return 26.81f * hz / (1960.0f + hz) - 0.53f; };
        const float top = bark(24000.0f), low = bark(0.0f);
        for (int k = 0; k < kBins; ++k)
            bandOf[k] = std::min(kBands - 1, static_cast<int>((bark(k * 48000.0f / kFft) - low) / (top - low) * kBands));
        std::fill(std::begin(gain), std::end(gain), 1.0f);
    }

    const Cx* Far(int blocksAgo, int channel) const { return far[(farAt - blocksAgo + 2 * kHistory) % kHistory][channel]; }

    // The filter's first block moves by `by`; what it has learnt stays with the sound it was learnt from.
    void MoveStart(int by) {
        if (by == 0) return;
        start += by;
        const auto take = [&](int to) {
            const int from = to + by;
            if (from >= 0 && from < kParts) {
                std::memcpy(way[to], way[from], sizeof(way[to]));
                std::memcpy(unsure[to], unsure[from], sizeof(unsure[to]));
            } else {
                for (int c = 0; c < 2; ++c) {
                    std::fill(std::begin(way[to][c]), std::end(way[to][c]), Cx{});
                    std::fill(std::begin(unsure[to][c]), std::end(unsure[to][c]), kUnsure);
                }
            }
        };
        if (by > 0) for (int p = 0; p < kParts; ++p) take(p);
        else for (int p = kParts - 1; p >= 0; --p) take(p);
    }

    void ForgetLag() {
        std::memset(static_cast<void*>(cross), 0, sizeof(cross));
        std::memset(farMean, 0, sizeof(farMean));
        std::memset(micMean, 0, sizeof(micMean));
        candidate = -1;
        candidateHeld = lagBlocks = 0;
    }

    // The reading moved by whole blocks against the writer: every delay moves with it.
    void ReadingMoved(int blocks) {
        ForgetLag();
        if (lag < 0) return;
        lag = std::clamp(lag + blocks, 0, kLags - 1);
        // The filter looks as much further back; what falls off either end is moved inside it.
        start += blocks;
        MoveStart(std::clamp(start, 0, kLags - 1) - start);
    }

    // One block of the speakers' signal. It is read by the clock of the microphone: a sample that comes late is left out, not played
    // late, or the way learnt so far would be wrong from then on.
    void PullFar(float (&out)[2][kHop]) {
        const uint64_t have = tap.written.load(std::memory_order_acquire);
        if (!flowing) {
            for (auto& channel : out) std::fill(std::begin(channel), std::end(channel), 0.0f);
            if (have < read + kHop + kCushion) return;
            read = have - kHop - kCushion;
            flowing = true;
            starved = 0;
            leastFill = INT64_MAX;
            fillBlocks = 0;
        }
        const uint64_t next = NextRead(have, read);
        if (next != read) {   // what was found and learnt stays; what the delay was being judged by is no longer in step
            read = next;
            ForgetLag();
        }
        const int64_t fill = static_cast<int64_t>(have) - static_cast<int64_t>(read);
        const int n = static_cast<int>(std::clamp<int64_t>(fill, 0, kHop));
        for (int i = 0; i < kHop; ++i)
            for (int c = 0; c < 2; ++c) out[c][i] = i < n ? tap.frame[(read + i) % Ring::kFrames][c] : 0.0f;
        read += kHop;
        starved = n > 0 ? 0 : starved + 1;
        if (starved >= kSilentBlocks) {
            flowing = false;
            read = have;
            return;
        }
        // The microphone's clock and the mix's are not one: the least fill of two seconds drifts off, and is put back by whole
        // blocks.
        leastFill = std::min(leastFill, fill - kHop);
        if (++fillBlocks < kFillBlocks) return;
        int blocks = 0;
        if (leastFill >= 2 * kHop + kCushion) blocks = static_cast<int>((leastFill - kCushion) / kHop);
        else if (leastFill < 0) blocks = -static_cast<int>((-leastFill + kHop - 1) / kHop);
        if (blocks != 0) {
            read += static_cast<int64_t>(blocks) * kHop;
            ReadingMoved(blocks);
        }
        leastFill = INT64_MAX;
        fillBlocks = 0;
    }

    // Which block of the speakers' past the microphone holds: the mean coherence over the voice's bins, for each lag.
    void FindLag(const Cx* mic) {
        for (int k = kLagLow; k < kLagHigh; ++k) micMean[k] = kLagKeep * micMean[k] + (1 - kLagKeep) * Power(mic[k]);
        float best = 0.0f, current = 0.0f;
        int at = -1;
        for (int l = 0; l < kLags; ++l) {
            const Cx* a = Far(l, 0);
            const Cx* b = Far(l, 1);
            float sum = 0.0f;
            for (int k = kLagLow; k < kLagHigh; ++k) {
                const Cx x = a[k] + b[k];
                farMean[l][k] = kLagKeep * farMean[l][k] + (1 - kLagKeep) * Power(x);
                cross[l][k] = kLagKeep * cross[l][k] +
                              (1 - kLagKeep) * Cx(mic[k].real() * x.real() + mic[k].imag() * x.imag(),
                                                  mic[k].imag() * x.real() - mic[k].real() * x.imag());
                sum += Power(cross[l][k]) / (farMean[l][k] * micMean[k] + 1e-12f);
            }
            sum /= kLagHigh - kLagLow;
            if (l == lag) current = sum;
            if (sum > best) {
                best = sum;
                at = l;
            }
        }
        if (++lagBlocks < 40) return;   // too little seen: everything coheres with itself
        if (at < 0 || best < kLagSure || (lag >= 0 && std::abs(at - lag) <= 1) || best < 1.5f * current) {
            candidateHeld = 0;
            return;
        }
        candidateHeld = std::abs(at - candidate) <= 1 ? candidateHeld + 1 : 0;
        candidate = at;
        if (candidateHeld < kLagHold) return;
        candidateHeld = 0;
        lag = at;
        // The filter moves only when the echo is not well inside it.
        if (lag < start || lag >= start + kParts / 2) MoveStart(std::max(0, lag - kLead) - start);
    }

    // Subtracts what came through the learnt way, and learns. `out` is the microphone without it, `echo` what was subtracted.
    void Cancel(const float (&mic)[kHop], float (&out)[kHop], float (&echo)[kHop]) {
        Cx y[kBins] = {};
        float unsureEcho[kBins] = {};
        for (int p = 0; p < kParts; ++p)
            for (int c = 0; c < 2; ++c) {
                const Cx* x = Far(start + p, c);
                const Cx* w = way[p][c];
                const float* u = unsure[p][c];
                for (int k = 0; k < kBins; ++k) {
                    y[k] += Cx(w[k].real() * x[k].real() - w[k].imag() * x[k].imag(), w[k].real() * x[k].imag() + w[k].imag() * x[k].real());
                    unsureEcho[k] += u[k] * Power(x[k]);
                }
            }
        float yTime[kFft], none[kFft];
        static const Cx zero[kBins] = {};
        fft.PairBack(y, zero, yTime, none, work);
        float errTime[kFft] = {};
        for (int i = 0; i < kHop; ++i) {
            echo[i] = yTime[kFft - kHop + i];
            errTime[kFft - kHop + i] = out[i] = mic[i] - echo[i];
        }
        Cx err[kBins], unused[kBins];
        std::memset(none, 0, sizeof(none));
        fft.Pair(errTime, none, err, unused, work);

        float step[kBins];
        for (int k = 0; k < kBins; ++k) {
            // What the error holds beside the echo not yet learnt: the player's voice and the room. This block's own is in it at once, or
            // the first syllable would be learnt as a room.
            nearPower[k] = 0.7f * nearPower[k] + 0.3f * Power(err[k]);
            step[k] = kWindow / (kWindow * unsureEcho[k] + nearPower[k] + 1e-9f);
        }
        for (int p = 0; p < kParts; ++p)
            for (int c = 0; c < 2; ++c) {
                const Cx* x = Far(start + p, c);
                Cx* w = way[p][c];
                float* u = unsure[p][c];
                for (int k = 0; k < kBins; ++k) {
                    const float g = step[k] * u[k];
                    w[k] = kStay * (w[k] + g * Cx(err[k].real() * x[k].real() + err[k].imag() * x[k].imag(),
                                                  err[k].imag() * x[k].real() - err[k].real() * x[k].imag()));
                    u[k] = kStay * kStay * (1.0f - kWindow * g * Power(x[k])) * u[k] + (1 - kStay * kStay) * Power(w[k]);
                }
            }
        // A part is one block long: what the steps put past it is cut, a few parts at a time.
        for (int n = 0; n < kConstrained; ++n) {
            Cx* const l = way[constrainAt][0];
            Cx* const r = way[constrainAt][1];
            float a[kFft], b[kFft];
            fft.PairBack(l, r, a, b, work);
            std::fill(a + kHop, a + kFft, 0.0f);
            std::fill(b + kHop, b + kFft, 0.0f);
            fft.Pair(a, b, l, r, work);
            constrainAt = (constrainAt + 1) % kParts;
        }
        // A filter that adds more than it takes away is wrong (the speakers were moved): the microphone goes out as it came, and the
        // filter starts over if it stays so.
        errKeep = 0.9f * errKeep + 0.1f * Energy(out, kHop);
        micKeep = 0.9f * micKeep + 0.1f * Energy(mic, kHop);
        if (errKeep > 1.5f * micKeep + 1e-9f) {
            std::copy(std::begin(mic), std::end(mic), out);
            if (errKeep > 8.0f * micKeep) {
                for (int p = 0; p < kParts; ++p)
                    for (int c = 0; c < 2; ++c) {
                        std::fill(std::begin(way[p][c]), std::end(way[p][c]), Cx{});
                        std::fill(std::begin(unsure[p][c]), std::end(unsure[p][c]), kUnsure);
                    }
                errKeep = micKeep;
            }
        }
    }

    // What is left of the echo goes down band by band. It gives the block before the one it is given.
    void Suppress(const float (&in)[kHop], const float (&echo)[kHop], float (&out)[kHop]) {
        std::memmove(outTime, outTime + kHop, kHop * sizeof(float));
        std::memmove(echoTime, echoTime + kHop, kHop * sizeof(float));
        std::copy(std::begin(in), std::end(in), outTime + kHop);
        std::copy(std::begin(echo), std::end(echo), echoTime + kHop);
        float a[kFft] = {}, b[kFft] = {};
        for (int i = 0; i < 2 * kHop; ++i) {
            a[i] = outTime[i] * window[i];
            b[i] = echoTime[i] * window[i];
        }
        Cx spec[kBins], echoSpec[kBins];
        fft.Pair(a, b, spec, echoSpec, work);
        float power[kBands] = {}, echoPower[kBands] = {};
        for (int k = 0; k < kBins; ++k) {
            power[bandOf[k]] += Power(spec[k]);
            echoPower[bandOf[k]] += Power(echoSpec[k]);
        }
        float farPower[kBands] = {};
        if (lag >= 0)
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < kBins; ++k) farPower[bandOf[k]] += std::max(Power(Far(lag, c)[k]), Power(Far(lag + 1, c)[k]));
        for (int n = 0; n < kBands; ++n) {
            echoTail[n] = std::max(echoPower[n], kTail * echoTail[n]);
            // How much of the echo is still there: where the rest rises and falls with the echo, by the slope of the two. A voice does not.
            const float dp = power[n] - outMean[n], de = echoTail[n] - echoMean[n];
            constexpr float kSlow = 0.02f;
            outMean[n] += kSlow * dp;
            echoMean[n] += kSlow * de;
            joint[n] += kSlow * (dp * de - joint[n]);
            joint2[n] += kSlow * (de * de - joint2[n]);
            // And the least that was left of it of late, which a voice cannot be under: a filter gone wrong shows there at once.
            outNow[n] += kNow * (power[n] - outNow[n]);
            echoNow[n] += kNow * (echoTail[n] - echoNow[n]);
            const float ratio = outNow[n] / (echoNow[n] + 1e-9f);
            least[n] = std::min({ratio, least[n] * kRise + 1e-6f, 1.0f});
            const float leak = std::max(std::clamp(joint[n] / (joint2[n] + 1e-12f), 0.003f, 1.0f), least[n]);
            // The same against the speakers themselves, once an echo was found: where the filter cannot follow (the high notes, when the
            // microphone's clock and the mix's run apart) it subtracts nothing, and what it subtracted tells nothing.
            farTail[n] = std::max(farPower[n], kTail * farTail[n]);
            farNow[n] += kNow * (farTail[n] - farNow[n]);
            farLeast[n] = lag < 0 ? 0.0f : std::min({outNow[n] / (farNow[n] + 1e-6f), farLeast[n] * kFarRise + 1e-7f, 4.0f});
            const float left = kOver * std::max(leak * echoTail[n], farLeast[n] * farTail[n]);
            const float want = std::max(kFloor, std::sqrt(std::max(0.0f, 1.0f - left / (power[n] + 1e-9f))));
            gain[n] = want < gain[n] ? want : gain[n] + 0.5f * (want - gain[n]);
        }
        for (int k = 0; k < kBins; ++k) spec[k] *= gain[bandOf[k]];
        static const Cx zero[kBins] = {};
        fft.PairBack(spec, zero, a, b, work);
        for (int i = 0; i < kHop; ++i) {
            out[i] = overlap[i] + a[i] * window[i];
            overlap[i] = a[kHop + i] * window[kHop + i];
        }
    }

    void Block(int16_t* samples) {
        float farNew[2][kHop];
        PullFar(farNew);
        float mic[kHop];
        std::copy(std::begin(micLate[micLateAt]), std::end(micLate[micLateAt]), mic);
        for (int i = 0; i < kHop; ++i) micLate[micLateAt][i] = static_cast<float>(samples[i]) / 32768.0f;
        micLateAt ^= 1;

        for (int c = 0; c < 2; ++c) {
            std::memmove(farTime[c], farTime[c] + kHop, (kFft - kHop) * sizeof(float));
            std::copy(std::begin(farNew[c]), std::end(farNew[c]), farTime[c] + kFft - kHop);
        }
        std::memmove(micTime, micTime + kHop, (kFft - kHop) * sizeof(float));
        std::copy(std::begin(mic), std::end(mic), micTime + kFft - kHop);
        farAt = (farAt + 1) % kHistory;
        fft.Pair(farTime[0], farTime[1], far[farAt][0], far[farAt][1], work);

        if (Energy(farTime[0], kFft) + Energy(farTime[1], kFft) > 1e-6f * kFft) {   // -60 dB: a silence teaches nothing
            Cx micSpec[kBins], unused[kBins];
            const float none[kFft] = {};
            fft.Pair(micTime, none, micSpec, unused, work);
            FindLag(micSpec);
        }
        float rest[kHop], echo[kHop], out[kHop];
        Cancel(mic, rest, echo);
        Suppress(rest, echo, out);
        for (int i = 0; i < kHop; ++i) samples[i] = static_cast<int16_t>(std::lround(std::clamp(out[i] * 32768.0f, -32768.0f, 32767.0f)));
    }
};

EchoCanceller::EchoCanceller() = default;
EchoCanceller::~EchoCanceller() = default;

void EchoCanceller::Start(const Ring& reference) {
    state_ = std::make_unique<State>(reference);
    delayMs_.store(-1, std::memory_order_relaxed);
}

void EchoCanceller::Stop() { state_.reset(); }

void EchoCanceller::Process(int16_t* samples) {
    if (!state_) return;
    // With no sound to hear there is no filter and no delay: the frame stays as it came until the reference has moved.
    if (!state_->Moved()) return;
    const DenormalsAreZero mode;
    for (int at = 0; at < kSamples; at += kHop) state_->Block(samples + at);
    delayMs_.store(state_->lag < 0 ? -1 : state_->lag * 10, std::memory_order_relaxed);
}

uint64_t NextRead(uint64_t written, uint64_t read) {
    return static_cast<int64_t>(written - read) > kLapFill ? written - kResume : read;
}

bool RunNextReadSelftest() {
    int pass = 0, total = 0;
    const auto check = [&](uint64_t written, uint64_t read, uint64_t expect, const char* what) {
        ++total;
        if (NextRead(written, read) == expect) {
            ++pass;
            return;
        }
        UE_LOGE("echo_canceller selftest FAIL: %s", what);
    };
    check(960, 0, 0, "a block and its cushion are read on");
    check(44000, 0, 0, "the greatest fill is read on");
    check(44001, 0, 43041, "one frame more goes on just behind the writer");
    check(200000, 1000, 199040, "a writer rounds ahead: on just behind it");
    check(1000, 1480, 1480, "a reading ahead of the writer stays");
    UE_LOGI("echo_canceller selftest: %d/%d checks passed", pass, total);
    return pass == total;
}

}  // namespace coop::voice
