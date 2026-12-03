// coop/interactables/decal_end_tally.cpp -- see coop/interactables/decal_end_tally.h.

#include "coop/interactables/decal_end_tally.h"

#include <cstring>
#include <mutex>
#include <vector>

namespace coop::decal_end_tally {
namespace {

constexpr size_t kCap = 1024;   // the ends kept: a drill reads the ends of one decal since its own Clear

struct End {
    Lane lane;
    std::wstring cls;
    ue_wrap::FVector at;
};

std::mutex g_lock;
std::vector<End> g_ends;

}  // namespace

void Note(Lane lane, const std::wstring& cls, const ue_wrap::FVector& at) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_ends.size() >= kCap) g_ends.erase(g_ends.begin());
    g_ends.push_back({lane, cls, at});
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
    for (const End& e : g_ends) {
        const float dx = e.at.X - at.X, dy = e.at.Y - at.Y, dz = e.at.Z - at.Z;
        if (e.lane == lane && (e.cls.empty() || e.cls == cls) && dx * dx + dy * dy + dz * dz <= tolCm * tolCm) ++n;
    }
    return n;
}

void Clear() {
    std::lock_guard<std::mutex> hold(g_lock);
    g_ends.clear();
}

}  // namespace coop::decal_end_tally
