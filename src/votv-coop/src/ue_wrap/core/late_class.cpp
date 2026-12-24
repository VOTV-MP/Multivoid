// ue_wrap/core/late_class.cpp -- see ue_wrap/core/late_class.h.

#include "ue_wrap/core/late_class.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>

namespace ue_wrap::late_class {
namespace {

namespace R = ue_wrap::reflection;

std::atomic<bool> g_counting{false};
std::atomic<uint64_t> g_total[static_cast<int>(Reader::Count)]{};

}  // namespace

void SetCounting(bool on) { g_counting.store(on, std::memory_order_relaxed); }

bool Counting() { return g_counting.load(std::memory_order_relaxed); }

void Note(Reader reader, void* cls, const wchar_t* name, int maxHops) {
    for (int hops = 0; cls && hops <= maxHops; ++hops, cls = R::SuperStructOf(cls)) {
        if (!R::NameEquals(R::NameOf(cls), name)) continue;
        if (g_total[static_cast<int>(reader)].fetch_add(1, std::memory_order_relaxed) == 0)
            UE_LOGI("late_class: a test for %ls answered no to one of its own, the class not listed yet (the first)", name);
        return;
    }
}

uint64_t Total(Reader reader) { return g_total[static_cast<int>(reader)].load(std::memory_order_relaxed); }

}  // namespace ue_wrap::late_class
