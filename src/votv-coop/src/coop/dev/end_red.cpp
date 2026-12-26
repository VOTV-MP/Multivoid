// coop/dev/end_red.cpp -- see coop/dev/end_red.h.

#include "coop/dev/end_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <cstddef>
#include <string>

namespace coop::dev::end_red {
namespace {

constexpr size_t kReds = static_cast<size_t>(Red::kCount);
const void* g_one[kReds] = {};
bool g_all[kReds] = {};
bool g_set = false;  // some entry of g_one holds an actor, or some entry of g_all is on

const std::string& Row() {
    static const std::string row = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::end_red);
        if (v != "off") UE_LOGW("end-red: end_red=%s -- a part of the ends the engine tells is off on purpose", v.c_str());
        return v;
    }();
    return row;
}

bool Deaf() {
    static const bool deaf = Row() == "deaf";
    return deaf;
}

void NoteSet() {
    g_set = false;
    for (size_t i = 0; i < kReds; ++i) g_set = g_set || g_one[i] || g_all[i];
}

}  // namespace

bool Armed() { return Deaf() || g_set; }

bool Is(Red red, const void* actor) {
    if (Deaf() && red != Red::NpcStillOurs) return true;
    const size_t i = static_cast<size_t>(red);
    return i < kReds && (g_all[i] || (actor && g_one[i] == actor));
}

void Set(Red red, const void* actor) {
    const size_t i = static_cast<size_t>(red);
    if (i >= kReds) return;
    g_one[i] = actor;
    NoteSet();
}

void SetAll(Red red) {
    const size_t i = static_cast<size_t>(red);
    if (i >= kReds) return;
    g_all[i] = true;
    g_set = true;
}

void Clear() {
    for (const void*& one : g_one) one = nullptr;
    for (bool& all : g_all) all = false;
    g_set = false;
}

bool Late() {
    static const bool late = Row() == "late";
    return late;
}

bool Ghost() {
    static const bool ghost = Row() == "ghost";
    return ghost;
}

bool Props() {
    static const bool props = Row() == "props";
    return props;
}

}  // namespace coop::dev::end_red
