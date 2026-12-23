// harness/boot_language.cpp -- see harness/boot_language.h.

#include "harness/boot_language.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"

#include <atomic>
#include <chrono>

namespace harness::boot_language {

std::string Ask() {
    std::string language;   // the body may write it: RunAndWait returns only once the body has run or faulted
    const auto asked = std::chrono::steady_clock::now();
    const int answered = ue_wrap::game_thread::RunAndWait([&language](std::atomic<int>& done) {
        language = ue_wrap::game_language::Current();
        done = 1;
    });
    if (answered != 1) language.clear();
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - asked);
    UE_LOGI("boot_language: the game thread answered '%s' after %lld ms", language.c_str(),
            static_cast<long long>(waited.count()));
    return language;
}

}  // namespace harness::boot_language
