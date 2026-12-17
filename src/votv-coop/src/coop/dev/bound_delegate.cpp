// coop/dev/bound_delegate.cpp -- see coop/dev/bound_delegate.h.

#include "coop/dev/bound_delegate.h"

#include <vector>

namespace coop::dev::bound_delegate {
namespace {

namespace R = ue_wrap::reflection;

struct Saved {
    MulticastDelegate* md;
    MulticastDelegate orig;
};
std::vector<Saved> g_saved;
std::vector<ScriptDelegate> g_buf;  // reserved once, never grown: the delegates point into it
int g_slotsLost = 0;

}  // namespace

ScriptDelegate EntryFor(void* widget, const R::FName& fnName) {
    const int32_t idx = R::InternalIndexOf(widget);
    return ScriptDelegate{idx, R::AllocateSlotSerial(idx), fnName};
}

void Reserve(size_t entries) {
    g_buf.clear();
    g_buf.reserve(entries);
}

bool BindOne(void* widget, int32_t off, const ScriptDelegate& entry) {
    auto* md = reinterpret_cast<MulticastDelegate*>(static_cast<uint8_t*>(widget) + off);
    g_saved.push_back({md, *md});
    if (md->num < md->max && md->data) {
        md->data[md->num++] = entry;
        return true;
    }
    if (md->max == 0 && md->num == 0 && g_buf.size() < g_buf.capacity()) {
        g_buf.push_back(entry);
        md->data = &g_buf.back();
        md->num = 1;
        md->max = 1;
        return true;
    }
    ++g_slotsLost;
    return false;
}

void Restore() {
    for (const Saved& s : g_saved) *s.md = s.orig;
    g_saved.clear();
    g_buf.clear();
}

void Forget() { g_saved.clear(); }

size_t Bound() { return g_saved.size(); }
int    SlotsLost() { return g_slotsLost; }

}  // namespace coop::dev::bound_delegate
