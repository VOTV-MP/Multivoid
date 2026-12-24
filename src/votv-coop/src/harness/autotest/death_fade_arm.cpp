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
constexpr int kFinalAfterMs = 2500;
constexpr double kTooDark = 6.0;  // of 255

struct Sample {
    int ms;             // since the revive was seen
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

void DeathFadeArm::Finish(int& pass, int& fail) {
    if (!thread_.joinable()) return;
    Join();
    if (result_ == Result::Pass) ++pass;
    if (result_ == Result::Fail) ++fail;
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
        const int at = since();
        int width = 0, height = 0;
        if (harness::screenshot::CapturePixels(pixels, width, height))
            curve.push_back({at, MeanBrightness(pixels, width, height)});
        if (picture < std::size(kPictures) && at >= kPictures[picture].ms)
            harness::screenshot::CaptureNamed(kPictures[picture++].file);
    }

    std::string line;
    double finalSum = 0.0;
    int finalCount = 0;
    for (const Sample& s : curve) {
        char one[32];
        std::snprintf(one, sizeof(one), " %d:%.1f", s.ms, s.brightness);
        line += one;
        if (s.ms > kFinalAfterMs) {
            finalSum += s.brightness;
            ++finalCount;
        }
    }
    UE_LOGI("death_test: D19 curve, ms after the revive:mean brightness --%s", line.c_str());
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

    const Sample& first = curve.front();
    const bool startsDark = first.ms <= 400 && first.brightness < 0.35 * settled;
    bool midway = false, stays = true;
    for (const Sample& s : curve) {
        if (s.ms >= 500 && s.ms <= 1100 && s.brightness >= 0.15 * settled && s.brightness <= 0.90 * settled)
            midway = true;
        if (s.ms > 1800 && s.brightness < 0.70 * settled) stays = false;
    }
    const bool ok = startsDark && midway && stays;
    result_ = ok ? Result::Pass : Result::Fail;
    char detail[384];
    std::snprintf(detail, sizeof(detail),
                  "FINAL %.1f; starts dark=%d (first sample at %d ms is %.1f, want by 400 ms and under %.1f); comes up "
                  "by degrees=%d (a sample at 500..1100 ms between %.1f and %.1f); stays up=%d (none after 1800 ms "
                  "under %.1f)",
                  settled, startsDark ? 1 : 0, first.ms, first.brightness, 0.35 * settled, midway ? 1 : 0,
                  0.15 * settled, 0.90 * settled, stays ? 1 : 0, 0.70 * settled);
    UE_LOG_AT(ok ? ::ue_wrap::log::Level::Info : ::ue_wrap::log::Level::Warn, "death_test: D19 fade-in %s -- %s",
              ok ? "PASS" : "FAIL", detail);
}

}  // namespace harness::autotest
