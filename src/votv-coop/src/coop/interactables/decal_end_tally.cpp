// coop/interactables/decal_end_tally.cpp -- see coop/interactables/decal_end_tally.h.

#include "coop/interactables/decal_end_tally.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <cstring>
#include <mutex>

namespace coop::decal_end_tally {
namespace {

constexpr size_t kCap = 1024;        // the ends kept: a drill reads the ends of one decal since its own Clear
constexpr size_t kClassChars = 48;   // a decal class name, cut at the end

struct End {
    Lane lane;
    wchar_t cls[kClassChars];
    ue_wrap::FVector at;
};

std::mutex g_lock;
End g_ring[kCap];
size_t g_head = 0, g_count = 0;   // the oldest end and how many are held: a full ring overwrites its oldest

}  // namespace

bool Armed() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) != "off";
    return on;
}

void Note(Lane lane, const std::wstring& cls, const ue_wrap::FVector& at) {
    if (!Armed()) return;
    std::lock_guard<std::mutex> hold(g_lock);
    End& e = g_ring[(g_head + g_count) % kCap];
    if (g_count == kCap) g_head = (g_head + 1) % kCap;
    else ++g_count;
    e.lane = lane;
    size_t i = 0;
    for (; i < cls.size() && i + 1 < kClassChars; ++i) e.cls[i] = cls[i];
    e.cls[i] = L'\0';
    e.at = at;
}

ue_wrap::FVector AtBits(uint32_t x, uint32_t y, uint32_t z) {
    ue_wrap::FVector v;
    std::memcpy(&v.X, &x, sizeof(x));
    std::memcpy(&v.Y, &y, sizeof(y));
    std::memcpy(&v.Z, &z, sizeof(z));
    return v;
}

uint32_t CountAt(Lane lane, const std::wstring& cls, const ue_wrap::FVector& at, float tolCm) {
    std::lock_guard<std::mutex> hold(g_lock);
    uint32_t n = 0;
    for (size_t k = 0; k < g_count; ++k) {
        const End& e = g_ring[(g_head + k) % kCap];
        const float dx = e.at.X - at.X, dy = e.at.Y - at.Y, dz = e.at.Z - at.Z;
        if (e.lane == lane && (e.cls[0] == L'\0' || cls == e.cls) && dx * dx + dy * dy + dz * dz <= tolCm * tolCm) ++n;
    }
    return n;
}

void Clear() {
    std::lock_guard<std::mutex> hold(g_lock);
    g_head = g_count = 0;
}

}  // namespace coop::decal_end_tally
