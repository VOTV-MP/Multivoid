// coop/dev/end_red.cpp -- see coop/dev/end_red.h.

#include "coop/dev/end_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <cstddef>

namespace coop::dev::end_red {
namespace {

constexpr size_t kReds = static_cast<size_t>(Red::kCount);
const void* g_one[kReds] = {};
bool g_set = false;  // some entry of g_one holds an actor

bool Deaf() {
    static const bool deaf = [] {
        const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::end_red) == "deaf";
        if (on) UE_LOGW("end-red: end_red=deaf -- the four lanes' end handlers are muted on purpose");
        return on;
    }();
    return deaf;
}

}  // namespace

bool Armed() { return Deaf() || g_set; }

bool Is(Red red, const void* actor) {
    if (Deaf() && red != Red::NpcStillOurs) return true;
    const size_t i = static_cast<size_t>(red);
    return actor && i < kReds && g_one[i] == actor;
}

void Set(Red red, const void* actor) {
    const size_t i = static_cast<size_t>(red);
    if (i >= kReds) return;
    g_one[i] = actor;
    g_set = false;
    for (const void* one : g_one) g_set = g_set || one;
}

void Clear() {
    for (const void*& one : g_one) one = nullptr;
    g_set = false;
}

}  // namespace coop::dev::end_red
