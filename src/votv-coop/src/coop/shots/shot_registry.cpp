// coop/shots/shot_registry.cpp -- see coop/shots/shot_registry.h.

#include "coop/shots/shot_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"

namespace coop::shots::registry {
namespace {

struct Entry {
    ue_wrap::CachedObjRef ref;
    Info                  info;
};

Entry  g_entries[kCap];
size_t g_count = 0;

void Erase(size_t i) {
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
    if (g_count == kCap) Erase(0);
    g_entries[g_count].ref.Set(actor);
    g_entries[g_count].info = info;
    ++g_count;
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

size_t Size() { return g_count; }

void Clear() {
    for (size_t i = 0; i < g_count; ++i) g_entries[i].ref.Reset();
    g_count = 0;
}

}  // namespace coop::shots::registry
