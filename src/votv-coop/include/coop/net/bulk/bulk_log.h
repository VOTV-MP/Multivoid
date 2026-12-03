// coop/net/bulk/bulk_log.h -- the one door every log line of the bulk transfer goes through. The process's log takes
// them unless a sink is set: the boot selftest drives scenarios that refuse, replay and abort on purpose, and sets a
// counting sink for its duration so those lines never reach the log. Any thread.

#pragma once

#include "ue_wrap/core/log.h"

namespace coop::net::bulk {

// A sink gets the formatted line. It runs on whichever thread logged, so it must be cheap and must not log.
using LogSink = void (*)(ue_wrap::log::Level level, const char* line);

// Printf-style, ANSI, like ue_wrap::log::Write; a line longer than the buffer is cut.
void Log(ue_wrap::log::Level level, const char* fmt, ...);

// Replaces the sink; null puts the process log back. Returns the sink it replaced. Any thread.
LogSink SetLogSink(LogSink sink);

}  // namespace coop::net::bulk

#define BULK_LOGI(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Info, __VA_ARGS__)
#define BULK_LOGW(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Warn, __VA_ARGS__)
#define BULK_LOGE(...) ::coop::net::bulk::Log(::ue_wrap::log::Level::Error, __VA_ARGS__)
