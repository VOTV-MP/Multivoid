// coop/world/spill_word_match.cpp -- see coop/world/spill_word_match.h.

#include "coop/world/spill_word_match.h"

#include "ue_wrap/actors/grime_spill.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <algorithm>
#include <vector>

namespace coop::spill_sync {
namespace {

constexpr size_t kFirstSweep = 64;

std::vector<ue_wrap::CachedObjRef> g_matched;   // the decals a host word is matched to, ended ones swept as the list doubles
size_t g_sweepAt = kFirstSweep;

bool IsMatched(void* decal) {
    for (const ue_wrap::CachedObjRef& r : g_matched)
        if (r.Is(decal)) return true;
    return false;
}

bool NotMatched(void* /*ctx*/, void* decal) { return !IsMatched(decal); }

void Add(void* decal) {
    if (g_matched.size() >= g_sweepAt) {
        g_matched.erase(std::remove_if(g_matched.begin(), g_matched.end(), [](const ue_wrap::CachedObjRef& r) { return !r.Alive(); }),
                        g_matched.end());
        g_sweepAt = std::max(kFirstSweep, g_matched.size() * 2);
    }
    ue_wrap::CachedObjRef ref;
    ref.Set(decal);
    g_matched.push_back(ref);
}

}  // namespace

bool ClaimUnmatched(const std::wstring& className, const ue_wrap::FVector& at) {
    void* const decal = ue_wrap::grime_spill::FindSpillWhere(className, at, kSameSpotCm, &NotMatched, nullptr);
    if (decal) Add(decal);
    return decal != nullptr;
}

void ClaimMade(void* decal) {
    if (decal) Add(decal);
}

void ResetMatches() {
    g_matched.clear();
    g_sweepAt = kFirstSweep;
}

}  // namespace coop::spill_sync
