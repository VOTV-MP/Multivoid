// harness/autotest/death_fade_arm.cpp -- see harness/autotest/death_fade_arm.h.

#include "harness/autotest/death_fade_arm.h"

#include "coop/player/revive_protection.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

constexpr int kStepMs = 100;
constexpr int kSpanMs = 3500;
constexpr int kStartByMs = 400;
constexpr int kMiddleFromMs = 400;
constexpr int kMiddleToMs = 1300;
constexpr int kUpAfterMs = 1800;
constexpr int kFinalAfterMs = 2500;
constexpr double kTooDark = 6.0;  // of 255

struct Sample {
    int before;         // ms since the revive was seen, as the capture was asked for
    int after;          // and as it returned: the window's thread serves it, and a busy one serves it late
    double brightness;  // 0 to 255
};

struct Picture {
    int ms;
    const wchar_t* file;
};
constexpr Picture kPictures[] = {
    {300, L"death-fade-0300.png"}, {900, L"death-fade-0900.png"}, {2500, L"death-fade-2500.png"}};

// The mean of the three channels over the picture without a tenth of it at every edge, where the HUD sits.
double MeanBrightness(const std::vector<uint32_t>& pixels, int width, int height) {
    const int left = width / 10, top = height / 10;
    uint64_t sum = 0, count = 0;
    for (int y = top; y < height - top; ++y) {
        for (int x = left; x < width - left; ++x) {
            const uint32_t p = pixels[static_cast<size_t>(y) * width + x];
            sum += ((p >> 16) & 0xFF) + ((p >> 8) & 0xFF) + (p & 0xFF);
            ++count;
        }
    }
    return count ? static_cast<double>(sum) / (3.0 * static_cast<double>(count)) : 0.0;
}

}  // namespace

void DeathFadeArm::Start() { thread_ = std::thread([this] { Run(); }); }

void DeathFadeArm::ShootBeforeRevive() {
    if (thread_.joinable()) harness::screenshot::CaptureNamed(L"death-fade-before.png");
}

void DeathFadeArm::Join() {
    if (!thread_.joinable()) return;
    stop_.store(true, std::memory_order_release);
    thread_.join();
}

bool DeathFadeArm::Finish(int& pass, int& fail) {
    if (!thread_.joinable()) return false;
    Join();
    const Result result = result_.load(std::memory_order_acquire);
    if (result == Result::Pass) ++pass;
    if (result == Result::Fail) ++fail;
    return result == Result::Inconclusive;
}

bool DeathFadeArm::EndedByFailure(int& pass, int& fail) {
    if (!thread_.joinable() || result_.load(std::memory_order_acquire) != Result::Fail) return false;
    Finish(pass, fail);
    UE_LOGI("death_test: VERDICT FAIL (%d pass / %d fail) -- D19 failed, so the legs after it were not run", pass, fail);
    UE_LOGI("death_test: DONE");
    return true;
}

void DeathFadeArm::Run() {
    // The protection window opens in the revive's own pump task, beside the fade's start.
    while (!coop::revive_protection::Active()) {
        if (stop_.load(std::memory_order_acquire)) {
            UE_LOGW("death_test: D19 fade-in INCONCLUSIVE -- no revive was seen, so there is nothing to sample");
            return;
        }
        ::Sleep(5);
    }
    const uint64_t revived = ::GetTickCount64();
    const auto since = [revived] { return static_cast<int>(::GetTickCount64() - revived); };

    std::vector<Sample> curve;
    std::vector<uint32_t> pixels;
    size_t picture = 0;
    for (int due = kStepMs; due <= kSpanMs && since() < kSpanMs + kStepMs; due += kStepMs) {
        if (const int wait = due - since(); wait > 0) ::Sleep(static_cast<DWORD>(wait));
        const int before = since();
        int width = 0, height = 0;
        if (harness::screenshot::CapturePixels(pixels, width, height)) {
            const int after = since();
            curve.push_back({before, after, MeanBrightness(pixels, width, height)});
        }
        if (picture < std::size(kPictures) && before >= kPictures[picture].ms)
            harness::screenshot::CaptureNamed(kPictures[picture++].file);
    }

    std::string line;
    double finalSum = 0.0, darkest = 255.0;
    int finalCount = 0;
    for (const Sample& s : curve) {
        char one[48];
        std::snprintf(one, sizeof(one), " %d-%d:%.1f", s.before, s.after, s.brightness);
        line += one;
        if (s.brightness < darkest) darkest = s.brightness;
        if (s.before > kFinalAfterMs) {
            finalSum += s.brightness;
            ++finalCount;
        }
    }
    UE_LOGI("death_test: D19 curve, ms after the revive (before-after the capture):mean brightness --%s", line.c_str());
    if (finalCount == 0) {
        UE_LOGW("death_test: D19 fade-in INCONCLUSIVE -- no sample after %d ms (%zu samples in all)", kFinalAfterMs,
                curve.size());
        return;
    }
    const double settled = finalSum / finalCount;
    if (settled < kTooDark) {
        UE_LOGW("death_test: D19 fade-in INCONCLUSIVE -- the place is too dark to judge (FINAL %.1f, under %.0f)",
                settled, kTooDark);
        return;
    }
    if (curve.front().after > kStartByMs) {
        UE_LOGW("death_test: D19 fade-in INCONCLUSIVE -- the first capture was done %d ms after the revive, too late to "
                "see its start (want %d)", curve.front().after, kStartByMs);
        return;
    }

    // Levels are shares of the range from the darkest sample to FINAL, so the HUD's own light and a dim room, which no
    // camera fade takes away, do not decide.
    const double range = settled - darkest;
    const auto level = [darkest, range](double share) { return darkest + share * range; };
    const bool wasDark = range >= settled / 3.0;
    bool startsDark = false, rises = false, stays = true;
    int middle = 0;
    double lowestMiddle = 0.0;
    for (const Sample& s : curve) {
        if (s.after <= kStartByMs && s.brightness < level(0.35)) startsDark = true;
        if (s.before >= kMiddleFromMs && s.after <= kMiddleToMs && s.brightness >= level(0.15) &&
            s.brightness <= level(0.90)) {
            if (middle > 0 && s.brightness - lowestMiddle >= 0.10 * range) rises = true;
            if (middle == 0 || s.brightness < lowestMiddle) lowestMiddle = s.brightness;
            ++middle;
        }
        if (s.before > kUpAfterMs && s.brightness < level(0.70)) stays = false;
    }
    const bool ok = wasDark && startsDark && rises && stays;
    char detail[448];
    std::snprintf(detail, sizeof(detail),
                  "FINAL %.1f FLOOR %.1f; was dark=%d (range %.1f, want %.1f or more); starts dark=%d (a sample done by "
                  "%d ms under %.1f); comes up by degrees=%d (%d samples in %d..%d ms between %.1f and %.1f, want two, "
                  "the later %.1f brighter); stays up=%d (none after %d ms under %.1f)",
                  settled, darkest, wasDark ? 1 : 0, range, settled / 3.0, startsDark ? 1 : 0, kStartByMs, level(0.35),
                  rises ? 1 : 0, middle, kMiddleFromMs, kMiddleToMs, level(0.15), level(0.90), 0.10 * range,
                  stays ? 1 : 0, kUpAfterMs, level(0.70));
    UE_LOG_AT(ok ? ::ue_wrap::log::Level::Info : ::ue_wrap::log::Level::Warn, "death_test: D19 fade-in %s -- %s",
              ok ? "PASS" : "FAIL", detail);
    result_.store(ok ? Result::Pass : Result::Fail, std::memory_order_release);
}

}  // namespace harness::autotest
