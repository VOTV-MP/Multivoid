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

// What the way to the module at `m` costs.
float ModuleLoss(const RadioField& f, RadioField::Place m, float x, float y) {
    const float outX = std::max({f.minX - x, x - f.maxX, 0.f}), outY = std::max({f.minY - y, y - f.maxY, 0.f});
    const float way = std::hypot(x - m.x, y - m.y) + (kModuleOutside - 1.f) * std::hypot(outX, outY);
    return kModuleLeast + (1.f - kModuleLeast) * way / kModuleReachCm;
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
    if (z < f.floorZ) return 1.f;
    if (!f.known) return 0.f;
    float loss = std::max(Covered(x, f.towerX, f.minX, f.maxX), Covered(y, f.towerY, f.minY, f.maxY));
    for (int i = 0; i < f.modules && i < RadioField::kMaxModules; ++i) loss = std::min(loss, ModuleLoss(f, f.module[i], x, y));
    return loss;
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
    RadioField noTower;
    noTower.floorZ = -500.f;
    check(near(RadioLossAt(noTower, 0.f, 0.f, -600.f), 1.f), "another map is out of reach with no fence read too");

    // The game's own map: the radio tower, the fence and the three coordinate towers.
    RadioField g{true, 1975.f, -3150.f, -70000.f, 70000.f, -70000.f, 70000.f, -500.f};
    const RadioField::Place towers[] = {{54000.f, -32655.f}, {-62450.f, -36980.f}, {10390.f, 44595.f}};
    auto covered = [&](float upTo) {
        int in = 0, all = 0;
        for (float x = -69000.f; x < 70000.f; x += 3000.f)
            for (float y = -69000.f; y < 70000.f; y += 3000.f, ++all) in += RadioLossAt(g, x, y, 0.f) < upTo;
        return static_cast<float>(in) / static_cast<float>(all);
    };
    const float bare = covered(0.7f);
    g.modules = 1;
    g.module[0] = towers[0];
    check(near(RadioLossAt(g, 54000.f, -32655.f, 0.f), kModuleLeast), "beside a module little is lost, and never nothing");
    check(RadioLossAt(g, 70000.f + 8000.f, -32655.f, 0.f) < 0.9f && RadioLossAt(g, 70000.f + 20000.f, -32655.f, 0.f) >= 1.f,
          "a module carries a little past the fence, not far past it");
    check(RadioLossAt(g, -70000.f, -30000.f, 0.f) >= 1.f, "the far side of the fence stays silent with one module");
    check(near(RadioLossAt(g, 1975.f, -3150.f, 0.f), 0.f), "a module takes nothing from the radio tower");
    check(near(RadioLossAt(g, 54000.f, -32655.f, -600.f), 1.f), "nor does it reach under the world");
    const float one = covered(0.7f);
    g.modules = 3;
    g.module[1] = towers[1];
    g.module[2] = towers[2];
    const float three = covered(0.7f);
    check(bare < one && one < three && three > 0.8f, "each module covers more of the map, all three nearly all of it");

    const float at[] = {ToneOverStaticDb(0.f), ToneOverStaticDb(0.5f), ToneOverStaticDb(0.9f), ToneOverStaticDb(1.f)};
    check(at[0] > at[1] && at[1] > at[2] && at[2] > at[3], "the static gains on the voice all the way out");
    check(at[0] > 10.f, "by the tower the voice stands well over the static");
    check(at[3] < -60.f, "at the fence no voice is left");
    if (pass == total)
        UE_LOGI("radio_signal selftest: ALL PASS (%d checks; a tone over the static at 0, 0.5, 0.9 and 1: %.1f, %.1f, %.1f, %.1f dB; the "
                "map under a loss of 0.7 with no module, one and three: %.2f, %.2f, %.2f)", total, at[0], at[1], at[2], at[3], bare, one, three);
    else
        UE_LOGE("radio_signal selftest: %d/%d checks passed", pass, total);
    return pass == total;
}

}  // namespace coop::voice
