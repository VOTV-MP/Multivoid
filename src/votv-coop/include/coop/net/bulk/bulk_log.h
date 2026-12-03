// coop/net/bulk/bulk_log.h -- the one door every log line of the bulk transfer goes through, and of the Save type's sink
// that the transfer calls. The process's log takes them unless a LogCapture is alive: the boot selftests drive scenarios
// that refuse, replay and abort on purpose, and hold those lines for their duration so they never reach the log, but a
// failing scenario can still show them. Any thread.

#pragma once

#include "ue_wrap/core/log.h"

#include <cstddef>

namespace coop::net::bulk {

// Printf-style, ANSI, like ue_wrap::log::Write; a line longer than the buffer is cut.
void Log(ue_wrap::log::Level level, const char* fmt, ...);

// While one is alive, every line the door gets is held instead of logged: counted by level, and the last kHeldLines kept.
// One at a time (the selftests run one after the other). Clear starts a scenario; PrintHeld writes the kept lines to the
// log at ERROR under a heading, which a failing scenario calls.
class LogCapture {
public:
    static constexpr size_t kHeldLines = 20;

    LogCapture();
    ~LogCapture();
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    void Clear();
    int Count(ue_wrap::log::Level level) const;
    // Whether a kept line contains `text`.
    bool Holds(const char* text) const;
    void PrintHeld(const char* heading) const;
};

}  // namespace coop::net::bulk

#define BULK_LOGI(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Info, __VA_ARGS__)
#define BULK_LOGW(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Warn, __VA_ARGS__)
#define BULK_LOGE(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Error, __VA_ARGS__)
