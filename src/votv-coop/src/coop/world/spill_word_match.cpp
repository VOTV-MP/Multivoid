// coop/world/spill_word_match.cpp -- see coop/world/spill_word_match.h.

#include "coop/world/spill_word_match.h"

#include "coop/world/spill_dev_flags.h"
#include "coop/interactables/grime_census.h"
#include "coop/interactables/grime_decal_client.h"
#include "ue_wrap/actors/grime_spill.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace coop::spill_sync {
namespace {

namespace GS = ue_wrap::grime_spill;

constexpr size_t kFirstSweep = 64;
constexpr float kDrillSpotCm = 0.05f;   // the spill drill's own "here": a decal this near counts for it, the lane's word wants kSameSpotCm

std::vector<ue_wrap::CachedObjRef> g_matched;   // the decals a host word is matched to, ended ones swept as the list doubles
size_t g_sweepAt = kFirstSweep;

// WORD TRACE (the spill_word_trace row): every word and the decal it is matched to, kept so the drill can say which ended.
struct Traced {
    ue_wrap::CachedObjRef decal;
    std::wstring className;
    ue_wrap::FVector at{};
    size_t word = 0;
    bool said = false;
};
std::vector<Traced> g_traced;
size_t g_words = 0;

std::vector<std::pair<std::wstring, uint32_t>> g_madeBy;   // DEV-DRILL: the words made, by class; only ever rises

bool IsMatched(void* decal) {
    for (const ue_wrap::CachedObjRef& r : g_matched)
        if (r.Is(decal)) return true;
    return false;
}

// A decal a grime element holds is not for a later word: one decal to one word, and to one element.
bool NotMatched(void* /*ctx*/, void* decal) { return !IsMatched(decal) && !coop::grime_decal_client::IsBound(decal); }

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

struct Spot {
    size_t here = 0;       // live decals of the class at the place
    size_t unmatched = 0;  // of them, the ones no word is matched to
};

bool CountSpot(void* ctx, void* decal) {
    auto* spot = static_cast<Spot*>(ctx);
    ++spot->here;
    if (!IsMatched(decal)) ++spot->unmatched;
    return false;   // never accepts: the walk only counts
}

// One line per word, once, when the trace is on: what the word is matched to and what else lies at its place.
void Trace(const char* how, const std::wstring& className, const ue_wrap::FVector& at, void* decal) {
    Spot same, wide;
    GS::FindSpillWhere(className, at, kSameSpotCm, &CountSpot, &same);
    GS::FindSpillWhere(className, at, kDrillSpotCm, &CountSpot, &wide);
    ++g_words;
    Traced t;
    t.decal.Set(decal);
    t.className = className;
    t.at = at;
    t.word = g_words;
    g_traced.push_back(t);
    UE_LOGI("spill-word #%zu: %ls at (%.3f %.3f %.3f) %s decal %p -- %zu here (%zu within %.2f cm), %zu of them matched to no word", g_words,
            className.c_str(), at.X, at.Y, at.Z, how, decal, same.here, wide.here, kDrillSpotCm, same.unmatched);
}

}  // namespace

bool ClaimUnmatched(const std::wstring& className, const ue_wrap::FVector& at) {
    void* const decal = GS::FindSpillWhere(className, at, kSameSpotCm, &NotMatched, nullptr);
    if (decal) {
        Add(decal);
        coop::grime_decal_client::OnWordDecal(decal);   // the decal a word is matched to enters the grime index
        coop::grime_census::MeasureBirth(decal, false, "claimed");
        if (SpillWordTraceOn()) Trace("claimed", className, at, decal);
    }
    return decal != nullptr;
}

void ClaimMade(void* decal) {
    if (!decal) return;
    Add(decal);
    coop::grime_decal_client::OnWordDecal(decal);   // the decal a word made enters the grime index
    coop::grime_census::MeasureBirth(decal, false, "made");
    const std::wstring cls = ue_wrap::reflection::ClassNameOf(decal);
    const auto row = std::find_if(g_madeBy.begin(), g_madeBy.end(), [&](const auto& r) { return r.first == cls; });
    if (row != g_madeBy.end()) ++row->second;
    else g_madeBy.emplace_back(cls, 1u);
    GS::Spill s;
    if (SpillWordTraceOn() && GS::ReadSpill(decal, s)) Trace("made", cls, s.location, decal);
}

uint32_t WordsMade(const wchar_t* className) {
    const auto row = std::find_if(g_madeBy.begin(), g_madeBy.end(), [&](const auto& r) { return r.first == className; });
    return row == g_madeBy.end() ? 0u : row->second;
}

void SayEndedMatches() {
    for (Traced& t : g_traced) {
        if (t.said || t.decal.Alive()) continue;
        t.said = true;
        UE_LOGI("spill-word #%zu: the decal %ls matched at (%.3f %.3f %.3f) has ended since", t.word, t.className.c_str(), t.at.X, t.at.Y, t.at.Z);
    }
}

void ResetMatches() {
    g_matched.clear();
    g_sweepAt = kFirstSweep;
    g_traced.clear();
    g_words = 0;
}

}  // namespace coop::spill_sync
