// ue_wrap/world/hexpillar.cpp -- see ue_wrap/world/hexpillar.h.

#include "ue_wrap/world/hexpillar.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::hexpillar {
namespace {

namespace R = ue_wrap::reflection;

R::InstanceOffset g_growth(L"a");

}  // namespace

bool IsClass(void* cls) { return cls && R::NameEquals(R::NameOf(cls), kClass); }

bool ReadGrowth(void* pillar, float& out) {
    const int32_t off = pillar ? g_growth.Of(pillar) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(pillar) + off, sizeof(out));
    return true;
}

bool WriteGrowth(void* pillar, float a) {
    const int32_t off = pillar ? g_growth.Of(pillar) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(pillar) + off, &a, sizeof(a));
    return true;
}

bool Draw(void* pillar) {
    void* const fn = pillar ? R::FindFunction(R::ClassOf(pillar), L"upd") : nullptr;
    return fn && R::CallFunction(pillar, fn, nullptr);
}

}  // namespace ue_wrap::hexpillar
