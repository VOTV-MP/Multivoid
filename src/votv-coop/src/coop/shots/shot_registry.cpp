// coop/shots/shot_registry.cpp -- see coop/shots/shot_registry.h.

#include "coop/shots/shot_registry.h"
#include "coop/dev/rpg_hardening_drill.h"

#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"

namespace coop::shots::registry {
namespace {

struct Entry {
    ue_wrap::CachedObjRef ref;
    Info                  info;
    bool                  sticky = false;  // its row's shot lives until its blast
    bool                  asked  = false;  // its blast ask was queued
};

Entry  g_entries[kCap];
size_t g_count    = 0;
size_t g_stickies = 0;   // the entries held that are sticky bombs
size_t g_rpgs = 0;

// The shots whose bomb died with no ask, until TakeRetired. A place for each entry the table can hold.
uint16_t g_retire[kCap] = {};
size_t   g_nRetire      = 0;
uint16_t g_retireRpg[kCap] = {};
size_t   g_nRetireRpg = 0;

// Bound the warnings when only live launchers' shots remain.
constexpr uint32_t kSaidCap = 20;
uint32_t           g_lostSaid = 0;

bool IsSticky(uint8_t row) {
    const Row* r = FindRow(row);
    return r && r->entryLifeMs == kUntilBlast;
}

// Whether the entry's actor is still the object its slot holds, by the slot and serial alone: a bomb that is dead is
// the question, and the world term of Alive is not part of it.
bool ActorGone(const Entry& e) { return !e.ref.Is(e.ref.Raw()); }

bool FlyingRpg(const Entry& e) { return e.info.row == kRpgRow && !e.asked; }

// Losing a registry slot is not the actor's death. Only the latter can end a copy without a blast ask.
void Erase(size_t i) {
    const Entry& gone = g_entries[i];
    if (gone.sticky) {
        --g_stickies;
        if (!gone.asked && ActorGone(gone) && g_nRetire < kCap) g_retire[g_nRetire++] = gone.info.seq;
    }
    if (gone.info.row == kRpgRow) {
        --g_rpgs;
        if (!gone.asked && ActorGone(gone) && g_nRetireRpg < kCap) g_retireRpg[g_nRetireRpg++] = gone.info.seq;
    }
    for (size_t j = i + 1; j < g_count; ++j) g_entries[j - 1] = g_entries[j];
    --g_count;
}

}  // namespace

void Add(void* actor, const Info& info) {
    if (!actor) return;
    for (size_t i = 0; i < g_count;) {
        if (g_entries[i].ref.Raw() == actor || !g_entries[i].ref.Alive())
            Erase(i);
        else
            ++i;
    }
    if (g_count == kCap) {
        size_t victim = 0;
        const bool protectRpg = !dev::rpg_hardening_drill::Red(dev::rpg_hardening_drill::Fault::RegistryCapacity);
        while (victim < g_count) {
            const Entry& e = g_entries[victim];
            if (e.asked || (!e.sticky && (!protectRpg || !FlyingRpg(e)))) break;
            ++victim;
        }
        if (victim == g_count) {
            // An untracked rocket is never sampled nor seen to die, so it is retired now: its SPENT ends the watchers'
            // copies at once rather than leaving them still at the muzzle until their silence ends them.
            const uint64_t refused = ++detail::MutCounters().registryRefused;
            if (info.row == kRpgRow && g_nRetireRpg < kCap) g_retireRpg[g_nRetireRpg++] = info.seq;
            if (g_lostSaid < kSaidCap) {
                ++g_lostSaid;
                UE_LOGW("shots: registry full of live launchers' shots, cannot track seq=%u row=%u (#%llu)",
                        static_cast<unsigned>(info.seq), static_cast<unsigned>(info.row),
                        static_cast<unsigned long long>(refused));
            }
            return;
        }
        Erase(victim);
    }
    Entry& e = g_entries[g_count++];
    e.ref.Set(actor);
    e.info   = info;
    e.sticky = IsSticky(info.row);
    e.asked  = false;
    if (e.sticky) ++g_stickies;
    if (e.info.row == kRpgRow) ++g_rpgs;
}

bool Find(void* actor, Info& out) {
    if (!actor) return false;
    for (size_t i = 0; i < g_count; ++i) {
        if (!g_entries[i].ref.Is(actor)) continue;
        out = g_entries[i].info;
        return true;
    }
    return false;
}

bool IsLiveSeq(uint16_t seq) {
    for (size_t i = 0; i < g_count; ++i)
        if (g_entries[i].info.seq == seq) return g_entries[i].ref.Alive();
    return false;
}

void MarkAsked(uint16_t seq) {
    for (size_t i = 0; i < g_count; ++i)
        if (g_entries[i].info.seq == seq) g_entries[i].asked = true;
}

void VisitFlyingRpgs(VisitRocket visit, void* context) {
    if (!g_rpgs) return;
    for (size_t i = 0; i < g_count; ++i) {
        const Entry& e = g_entries[i];
        if (!FlyingRpg(e)) continue;
        if (void* actor = e.ref.Get()) visit(actor, e.info.seq, context);
    }
}

bool WatchingRpgs() { return g_rpgs != 0 || g_nRetireRpg != 0; }

size_t TakeRetiredRpgs(uint16_t* out, size_t cap) {
    for (size_t i = 0; i < g_count;) {
        if (g_entries[i].info.row == kRpgRow && ActorGone(g_entries[i]))
            Erase(i);
        else
            ++i;
    }
    const size_t n = g_nRetireRpg < cap ? g_nRetireRpg : cap;
    for (size_t i = 0; i < n; ++i) out[i] = g_retireRpg[i];
    for (size_t i = n; i < g_nRetireRpg; ++i) g_retireRpg[i - n] = g_retireRpg[i];
    g_nRetireRpg -= n;
    return n;
}

bool WatchingStickies() { return g_stickies != 0 || g_nRetire != 0; }

size_t TakeRetired(uint16_t* out, size_t cap) {
    for (size_t i = 0; i < g_count;) {
        if (g_entries[i].sticky && ActorGone(g_entries[i]))
            Erase(i);
        else
            ++i;
    }
    size_t n = 0;
    while (n < g_nRetire && n < cap) {
        out[n] = g_retire[n];
        ++n;
    }
    for (size_t j = n; j < g_nRetire; ++j) g_retire[j - n] = g_retire[j];
    g_nRetire -= n;
    return n;
}

size_t Size() { return g_count; }

void Clear() {
    for (size_t i = 0; i < g_count; ++i) g_entries[i].ref.Reset();
    g_count    = 0;
    g_stickies = 0;
    g_nRetire  = 0;
    g_rpgs = 0;
    g_nRetireRpg = 0;
    g_lostSaid = 0;
}

}  // namespace coop::shots::registry
