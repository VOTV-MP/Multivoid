// ue_wrap/actors/slapper_summoner.cpp -- see ue_wrap/actors/slapper_summoner.h.

#include "ue_wrap/actors/slapper_summoner.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstring>

namespace ue_wrap::slapper_summoner {
namespace {

namespace R = ue_wrap::reflection;

R::InstanceOffset g_start{L"start"};
R::InstanceOffset g_radius{L"radius"};
R::BoolOffset g_spawned{L"spawned"};

}  // namespace

bool Read(void* component, State& out) {
    if (!component) return false;
    const int32_t start = g_start.Of(component);
    const int32_t radius = g_radius.Of(component);
    int32_t byte = 0;
    uint8_t mask = 0;
    if (start < 0 || radius < 0 || !g_spawned.Of(component, byte, mask)) return false;
    const auto* const raw = static_cast<const uint8_t*>(component);
    std::memcpy(&out.start, raw + start, sizeof(out.start));
    std::memcpy(&out.radius, raw + radius, sizeof(out.radius));
    out.spawned = (raw[byte] & mask) != 0;
    out.thing = R::OuterOf(component);
    return out.thing != nullptr;
}

bool SetStart(void* component, const FVector& start) {
    const int32_t off = component ? g_start.Of(component) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(component) + off, &start, sizeof(start));
    return true;
}

}  // namespace ue_wrap::slapper_summoner
