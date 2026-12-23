// ui/host_tools/dev_creature_entries.cpp -- see ui/host_tools/dev_creature_entries.h.

#include "ui/host_tools/dev_creature_entries.h"

#include <mutex>

namespace ui::host_tools::dev_creatures {
namespace {

struct DevEntry { std::string label; void (*spawn)(); };
std::mutex g_devMutex;
std::vector<DevEntry> g_dev;   // guarded by g_devMutex

}  // namespace

void AddDevEntry(const char* label, void (*spawn)()) {
    if (!label || !spawn) return;
    std::lock_guard<std::mutex> lock(g_devMutex);
    for (const DevEntry& e : g_dev)
        if (e.label == label) return;
    g_dev.push_back({label, spawn});
}

std::vector<std::pair<std::string, void (*)()>> DevEntries() {
    std::vector<std::pair<std::string, void (*)()>> out;
    std::lock_guard<std::mutex> lock(g_devMutex);
    for (const DevEntry& e : g_dev) out.emplace_back(e.label, e.spawn);
    return out;
}

}  // namespace ui::host_tools::dev_creatures
