// coop/voice/radio_signal.cpp -- see coop/voice/radio_signal.h.

#include "coop/voice/radio_signal.h"

#include "coop/voice/radio_fx.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>

namespace coop::voice {
namespace {

// The part of the way from `from` to the edge on that side that `at` has covered. A tower outside the fence has no such way.
float Covered(float at, float from, float lo, float hi) {
    const float way = at >= from ? hi - from : from - lo;
    return way > 0.f ? std::fabs(at - from) / way : 0.f;
}

// How a steady 1 kHz tone comes through at `loss`: the tone's level over the static's, in dB.
float ToneOverStaticDb(float loss) {
    RadioFx fx;
    fx.Start(12345u, loss);
    double tone = 1e-12, hiss = 1e-12;
    for (int i = 0; i < 4 * 48000; ++i) {
        float noise = 0.f;
        const float y = fx.Process(0.2f * std::sin(6.2831853f * 1000.f * static_cast<float>(i % 48000) / 48000.f), noise);
        tone += static_cast<double>(y) * y;
        noise *= kRadioStatic;
        hiss += static_cast<double>(noise) * noise;
    }
    return static_cast<float>(10.0 * std::log10(tone / hiss));
}

}  // namespace

float RadioLossAt(const RadioField& f, float x, float y, float z) {
    if (!f.known) return 0.f;
    if (z < f.floorZ) return 1.f;
    return std::max(Covered(x, f.towerX, f.minX, f.maxX), Covered(y, f.towerY, f.minY, f.maxY));
}

bool RunRadioSignalSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("radio_signal selftest FAIL: %s", what);
    };
    const RadioField f{true, 100.f, -200.f, -1000.f, 1000.f, -1000.f, 1000.f, -500.f};
    auto at0 = [&](float x, float y) { return RadioLossAt(f, x, y, 0.f); };
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };
    check(near(at0(100.f, -200.f), 0.f), "nothing is lost at the tower");
    check(near(at0(1000.f, 0.f), 1.f) && near(at0(-1000.f, 0.f), 1.f) && near(at0(0.f, 1000.f), 1.f) &&
              near(at0(0.f, -1000.f), 1.f),
          "each side of the fence is the end of the way");
    check(at0(990.f, 990.f) < 1.f && at0(1100.f, 0.f) > 1.f, "a corner is inside, a step past the fence is not");
    bool rises = true;
    for (int i = 1; i <= 20; ++i)
        rises = rises && at0(100.f + 45.f * i, -200.f - 40.f * i) > at0(100.f + 45.f * (i - 1), -200.f - 40.f * (i - 1));
    check(rises, "a step away from the tower always costs");
    check(near(RadioLossAt(f, 100.f, -200.f, -600.f), 1.f), "under the world everything is lost, right under the tower too");
    check(near(RadioLossAt(RadioField{}, 5e5f, 5e5f, -5e5f), 0.f), "with no fence read distance costs nothing");

    const float at[] = {ToneOverStaticDb(0.f), ToneOverStaticDb(0.5f), ToneOverStaticDb(0.9f), ToneOverStaticDb(1.f)};
    check(at[0] > at[1] && at[1] > at[2] && at[2] > at[3], "the static gains on the voice all the way out");
    check(at[0] > 10.f, "by the tower the voice stands well over the static");
    check(at[3] < -60.f, "at the fence no voice is left");
    if (pass == total)
        UE_LOGI("radio_signal selftest: ALL PASS (%d checks; a tone over the static at 0, 0.5, 0.9 and 1: %.1f, %.1f, %.1f, %.1f dB)", total,
                at[0], at[1], at[2], at[3]);
    else
        UE_LOGE("radio_signal selftest: %d/%d checks passed", pass, total);
    return pass == total;
}

}  // namespace coop::voice
