// coop/net/bulk/bulk_log.cpp -- see coop/net/bulk/bulk_log.h.

#include "coop/net/bulk/bulk_log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>

namespace coop::net::bulk {
namespace {

using ue_wrap::log::Level;

std::atomic<bool> g_capturing{false};
std::mutex g_heldMu;
int g_counts[3] = {};          // per Level, since the last Clear
std::deque<std::string> g_held;  // the last LogCapture::kHeldLines lines

int Slot_(Level level) { return level == Level::Info ? 0 : level == Level::Warn ? 1 : 2; }

}  // namespace

void Log(Level level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    // Both branches format in the log's own UTF-8 locale (FormatV / WriteV), so a wide string of a non-ASCII path reads
    // the same held as written.
    if (g_capturing.load(std::memory_order_acquire)) {
        std::string line = ue_wrap::log::FormatV(fmt, args);
        std::lock_guard<std::mutex> lk(g_heldMu);
        ++g_counts[Slot_(level)];
        g_held.emplace_back(std::move(line));
        if (g_held.size() > LogCapture::kHeldLines) g_held.pop_front();
    } else {
        ue_wrap::log::WriteV(level, fmt, args);
    }
    va_end(args);
}

LogCapture::LogCapture() {
    Clear();
    g_capturing.store(true, std::memory_order_release);
}

LogCapture::~LogCapture() { g_capturing.store(false, std::memory_order_release); }

void LogCapture::Clear() {
    std::lock_guard<std::mutex> lk(g_heldMu);
    for (int& c : g_counts) c = 0;
    g_held.clear();
}

int LogCapture::Count(Level level) const {
    std::lock_guard<std::mutex> lk(g_heldMu);
    return g_counts[Slot_(level)];
}

bool LogCapture::Holds(const char* text) const {
    std::lock_guard<std::mutex> lk(g_heldMu);
    for (const std::string& l : g_held)
        if (l.find(text) != std::string::npos) return true;
    return false;
}

void LogCapture::PrintHeld(const char* heading) const {
    std::deque<std::string> take;
    {
        std::lock_guard<std::mutex> lk(g_heldMu);
        take = g_held;
    }
    ue_wrap::log::Write(Level::Error, "%s (the last %zu muted line(s)):", heading, take.size());
    for (const std::string& l : take) ue_wrap::log::Write(Level::Error, "  | %s", l.c_str());
}

}  // namespace coop::net::bulk
