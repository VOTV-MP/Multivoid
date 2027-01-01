// coop/dev/echo_drill_filter.cpp -- part A of the echo drill (coop/dev/echo_drill.h): the filter alone, on a thread of its own, faster
// than real time. The reference is written in the engine's blocks of 1024 frames, ahead of the microphone's frames of 960. The points
// are asked in order and the first that does not hold ends the part.

#include "echo_drill_detail.h"

#include "coop/voice/echo_canceller.h"
#include "ue_wrap/engine/game_mix_tap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <random>
#include <thread>

namespace coop::dev::echo_drill::detail {
namespace {

namespace V = coop::voice;
using Ring = ue_wrap::game_mix_tap::Ring;
using Signal = std::vector<float>;
using Clip = std::vector<int16_t>;

constexpr size_t kRate = 48000;
constexpr size_t kFrame = V::EchoCanceller::kSamples;
constexpr size_t kLate = 1440;                      // the filter's output against its input
constexpr size_t kWrite = 1024;                     // the engine's block
constexpr size_t kTaps = 40;
constexpr size_t kTapGap = 144;                     // 3 ms: the taps span 120 ms
constexpr size_t kShortWay = 1920, kLongWay = 11040;  // 40 and 230 ms
constexpr double kEchoDb = -12.0;
constexpr double kDrift = 100e-6;                   // the microphone's clock against the reference's

float Sample(const Clip& clip, size_t at) { return clip[at % clip.size()] / 32768.f; }

// The room: forty taps falling by 40 dB over 120 ms, their energy 12 dB under the reference's.
struct Room {
    float tap[kTaps];
    Room() {
        std::mt19937 rng(0x726F6F6D);
        double energy = 0.0;
        for (size_t k = 0; k < kTaps; ++k) {
            const double fall = std::pow(10.0, -40.0 * static_cast<double>(k) / (kTaps - 1) / 20.0);
            tap[k] = static_cast<float>((rng() & 1) ? fall : -fall);
            energy += fall * fall;
        }
        const float scale = static_cast<float>(std::sqrt(std::pow(10.0, kEchoDb / 10.0) / energy));
        for (float& a : tap) a *= scale;
    }
    // What the room makes of `ref` at sample `at`, `delay` samples late.
    float At(const Clip& ref, size_t at, size_t delay) const {
        float sum = 0.f;
        for (size_t k = 0; k < kTaps; ++k) {
            const size_t back = delay + k * kTapGap;
            if (at >= back) sum += tap[k] * Sample(ref, at - back);
        }
        return sum;
    }
    Signal Echo(const Clip& ref, size_t seconds, size_t delay) const {
        Signal s(seconds * kRate);
        for (size_t n = 0; n < s.size(); ++n) s[n] = At(ref, n, delay);
        return s;
    }
};

struct Cost {
    double sumMs = 0.0, worstMs = 0.0;
    size_t frames = 0;
};

// The filter over `mic`, with `ref` written ahead of it (null: a silent reference). The result holds the whole frames of `mic`.
Signal Filtered(const Signal& mic, const Clip* ref, Cost& cost) {
    const auto ring = std::make_unique<Ring>();
    V::EchoCanceller filter;
    filter.Start(*ring);
    Signal out;
    out.reserve(mic.size());
    std::vector<float> block(kWrite * 2, 0.f);
    size_t written = 0;
    for (size_t at = 0; at + kFrame <= mic.size(); at += kFrame) {
        for (; written < at + kFrame; written += kWrite) {
            for (size_t i = 0; i < kWrite; ++i) block[2 * i] = block[2 * i + 1] = ref ? Sample(*ref, written + i) : 0.f;
            ring->Write(block.data(), static_cast<int>(kWrite), 2);
        }
        int16_t frame[kFrame];
        for (size_t i = 0; i < kFrame; ++i)
            frame[i] = static_cast<int16_t>(std::clamp(mic[at + i] * 32768.f, -32768.f, 32767.f));
        const auto from = std::chrono::steady_clock::now();
        filter.Process(frame);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        cost.sumMs += ms;
        cost.worstMs = std::max(cost.worstMs, ms);
        ++cost.frames;
        for (size_t i = 0; i < kFrame; ++i) out.push_back(frame[i] / 32768.f);
    }
    return out;
}

double Ratio(double over, double under) { return 10.0 * std::log10((over + 1e-20) / (under + 1e-20)); }

// How far `out`, moved back by the filter's delay, is under `in` over [fromSecond, toSecond), in dB.
double Under(const Signal& in, const Signal& out, size_t fromSecond, size_t toSecond) {
    double a = 0.0, b = 0.0;
    for (size_t n = fromSecond * kRate; n < toSecond * kRate; ++n) {
        a += static_cast<double>(in[n]) * in[n];
        b += static_cast<double>(out[n + kLate]) * out[n + kLate];
    }
    return Ratio(a, b);
}

void End(FilterRun& run, bool invalid, bool pass, const char* fmt, ...) {
    run.invalid = invalid;
    run.pass = pass;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(run.what, sizeof(run.what), fmt, args);
    va_end(args);
}

void Judge(const Clips& clips, FilterRun& run) {
    const Room room;
    Cost cost;
    // Points 0 and 1: the echo alone, the short way and the long one. The control hears a silent reference.
    double echo[2] = {};
    const size_t way[2] = {kShortWay, kLongWay};
    for (int i = 0; i < 2; ++i) {
        const Signal mic = room.Echo(clips.played, 11, way[i]);
        const double control = Under(mic, Filtered(mic, nullptr, cost), 5, 10);
        if (control >= 3.0)
            return End(run, true, false, "A: with a silent reference the echo went down %.1f dB (%zu ms)", control, way[i] / 48);
        echo[i] = Under(mic, Filtered(mic, &clips.played, cost), 5, 10);
        Info("A: the echo %zu ms late went down %.1f dB, %.1f dB with a silent reference", way[i] / 48, echo[i], control);
        if (echo[i] < 20.0) return End(run, false, false, "A: the echo %zu ms late went down %.1f dB, under 20", way[i] / 48, echo[i]);
    }
    // Point 2: a voice that is not in the reference passes.
    Signal alone(11 * kRate);
    for (size_t n = 0; n < alone.size(); ++n) alone[n] = Sample(clips.voice, n);
    const double silent = Under(alone, Filtered(alone, nullptr, cost), 5, 10);
    if (std::fabs(silent) > 1.0) return End(run, false, false, "A: the voice with a silent reference moved %.1f dB, over 1", silent);
    const double playing = Under(alone, Filtered(alone, &clips.played, cost), 5, 10);
    Info("A: the voice alone moved %.1f dB with a silent reference and %.1f dB with one playing", silent, playing);
    if (std::fabs(playing) > 3.0) return End(run, false, false, "A: the voice with a reference playing moved %.1f dB, over 3", playing);

    // Point 3: the voice over the echo. In the voice's pauses the echo stays down; in its loud blocks the voice stays.
    double pauseUnder = 0.0, shareDb = 0.0;
    {
        const Signal back = room.Echo(clips.played, 16, kShortWay);
        Signal mic(back);
        for (size_t n = 0; n < mic.size(); ++n) mic[n] += Sample(clips.voice, n);
        const Signal out = Filtered(mic, &clips.played, cost);
        double echoed = 0.0, left = 0.0, along = 0.0, square = 0.0;
        int quiet = 0, pauses = 0, loud = 0;
        for (size_t at = 0; at + kFrame <= 15 * kRate; at += kFrame) {
            double energy = 0.0;
            for (size_t i = 0; i < kFrame; ++i) energy += static_cast<double>(Sample(clips.voice, at + i)) * Sample(clips.voice, at + i);
            const double db = Ratio(energy / kFrame, 1.0);
            quiet = db < -50.0 ? quiet + 1 : 0;
            if (at < 5 * kRate) continue;
            if (quiet >= 3) {
                ++pauses;
                for (size_t i = 0; i < kFrame; ++i) {
                    echoed += static_cast<double>(back[at + i]) * back[at + i];
                    left += static_cast<double>(out[at + i + kLate]) * out[at + i + kLate];
                }
            } else if (db > -35.0) {
                ++loud;
                for (size_t i = 0; i < kFrame; ++i) {
                    const double voice = Sample(clips.voice, at + i);
                    along += voice * out[at + i + kLate];
                    square += voice * voice;
                }
            }
        }
        if (!pauses || !loud)
            return End(run, true, false, "A: clip N has %d blocks of pause and %d loud ones over seconds 5 to 15", pauses, loud);
        pauseUnder = Ratio(echoed, left);
        shareDb = 20.0 * std::log10(std::fabs(along / square) + 1e-9);
        Info("A: over the echo, %d blocks of pause are %.1f dB under it; %d loud blocks keep the voice within %.1f dB", pauses,
             pauseUnder, loud, shareDb);
        if (pauseUnder < 12.0) return End(run, false, false, "A: in the voice's pauses the echo went down %.1f dB, under 12", pauseUnder);
        if (std::fabs(shareDb) > 3.0) return End(run, false, false, "A: the voice over the echo moved %.1f dB, over 3", shareDb);
    }

    // Point 4: the microphone's clock 100 ppm off the reference's, for a minute.
    double drift = 0.0;
    {
        Signal mic(61 * kRate);
        for (size_t n = 0; n < mic.size(); ++n) {
            const double t = static_cast<double>(n) * (1.0 + kDrift);
            const size_t at = static_cast<size_t>(t);
            const float a = room.At(clips.played, at, kShortWay), b = room.At(clips.played, at + 1, kShortWay);
            mic[n] = a + (b - a) * static_cast<float>(t - static_cast<double>(at));
        }
        drift = Under(mic, Filtered(mic, &clips.played, cost), 55, 60);
        Info("A: with the clocks 100 ppm apart the echo is %.1f dB down in the sixtieth second", drift);
        if (drift < 10.0) return End(run, false, false, "A: with a drifting clock the echo went down %.1f dB, under 10", drift);
    }

    // Point 5: the time of one 20 ms frame.
    End(run, false, true,
        "A: echo down %.1f and %.1f dB; voice alone %.1f and %.1f dB; pauses %.1f dB under; voice kept %.1f dB; drift %.1f dB; "
        "%.2f ms a frame, worst %.2f",
        echo[0], echo[1], silent, playing, pauseUnder, shareDb, drift, cost.sumMs / cost.frames, cost.worstMs);
}

}  // namespace

std::shared_ptr<FilterRun> StartFilterRun(std::shared_ptr<const Clips> clips) {
    auto run = std::make_shared<FilterRun>();
    std::thread([run, clips] {
        Judge(*clips, *run);
        Info("%s", run->what);
        run->done.store(true, std::memory_order_release);
    }).detach();
    return run;
}

}  // namespace coop::dev::echo_drill::detail
