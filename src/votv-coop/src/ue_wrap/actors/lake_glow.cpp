// ue_wrap/actors/lake_glow.cpp -- see ue_wrap/actors/lake_glow.h.

#include "ue_wrap/actors/lake_glow.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::lake_glow {

namespace R = reflection;

void* Current() {
    void* const gamemode = world_singleton::Gamemode();
    const int32_t off = gamemode ? R::FindPropertyOffset(R::ClassOf(gamemode), L"event_lakeglow") : -1;
    if (off < 0) return nullptr;
    void* glow = nullptr;
    std::memcpy(&glow, static_cast<const uint8_t*>(gamemode) + off, sizeof(glow));
    return glow && R::IsLive(glow) ? glow : nullptr;
}

bool ReadActive(void* glow, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!glow || !R::FindBoolProperty(R::ClassOf(glow), L"isActive", off, mask) || off < 0 || mask == 0) return false;
    on = (static_cast<const uint8_t*>(glow)[off] & mask) != 0;
    return true;
}

bool SetActive(void* glow, bool on) {
    if (!glow || !R::IsLive(glow)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(glow), L"SetActive"));
    return f.valid() && f.Set<bool>(L"activate", on) && Call(glow, f);
}

}  // namespace ue_wrap::lake_glow
