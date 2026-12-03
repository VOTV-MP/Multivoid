// coop/net/bulk/bulk_log.cpp -- see coop/net/bulk/bulk_log.h.

#include "coop/net/bulk/bulk_log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace coop::net::bulk {
namespace {

std::atomic<LogSink> g_sink{nullptr};

}  // namespace

void Log(ue_wrap::log::Level level, const char* fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (const LogSink sink = g_sink.load(std::memory_order_acquire)) {
        sink(level, line);
        return;
    }
    ue_wrap::log::Write(level, "%s", line);
}

LogSink SetLogSink(LogSink sink) { return g_sink.exchange(sink, std::memory_order_acq_rel); }

}  // namespace coop::net::bulk
