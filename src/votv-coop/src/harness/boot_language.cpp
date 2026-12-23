// harness/boot_language.cpp -- see harness/boot_language.h.

#include "harness/boot_language.h"

#include "coop/session/shutdown.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <memory>

namespace harness::boot_language {
namespace {

// How often the wait wakes to see whether the process is shutting down. Nothing is decided by it.
constexpr DWORD kShutdownLookMs = 100;

// Shared with the posted task, so a wait that left on shutdown leaves it nothing freed to write.
struct Answer {
    HANDLE      done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::string language;
    ~Answer() {
        if (done) ::CloseHandle(done);
    }
};

}  // namespace

std::string Ask() {
    const auto answer = std::make_shared<Answer>();
    if (!answer->done) {
        UE_LOGW("boot_language: the event to wait on was not made (error %lu)", ::GetLastError());
        return {};
    }
    const unsigned long long asked = ::GetTickCount64();
    ue_wrap::game_thread::Post([answer] {
        // Set as the pump unwinds past this frame too, so a call that faulted still ends the wait.
        struct Signal {
            HANDLE done;
            ~Signal() { ::SetEvent(done); }
        } signal{answer->done};
        answer->language = ue_wrap::game_language::Current();
    });
    for (;;) {
        const DWORD woke = ::WaitForSingleObject(answer->done, kShutdownLookMs);
        if (woke == WAIT_OBJECT_0) break;
        if (woke != WAIT_TIMEOUT || coop::shutdown::IsShuttingDown()) return {};
    }
    UE_LOGI("boot_language: the game thread answered '%s' after %llu ms", answer->language.c_str(),
            ::GetTickCount64() - asked);
    return answer->language;
}

}  // namespace harness::boot_language
