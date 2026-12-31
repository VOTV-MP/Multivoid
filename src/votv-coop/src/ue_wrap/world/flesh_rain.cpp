// ue_wrap/world/flesh_rain.cpp -- see ue_wrap/world/flesh_rain.h.

#include "ue_wrap/world/flesh_rain.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace ue_wrap::flesh_rain {
namespace {

constexpr const wchar_t* kClass = L"event_fleshRain_C";
constexpr const wchar_t* kPath = L"/Game/objects/event_fleshRain.event_fleshRain_C";

uint8_t* CounterOf(void* rain) {
    static reflection::InstanceOffset s_i{L"i"};
    const int32_t off = rain ? s_i.Of(rain) : -1;
    return off < 0 ? nullptr : static_cast<uint8_t*>(rain) + off;
}

}  // namespace

void* Begin() {
    void* cls = object_index::ClassByName(kClass);
    if (!cls) cls = asset_load::LoadObjectByPath(kPath);
    return cls ? engine::BeginDeferredSpawn(cls, FVector{}, FRotator{}, /*collision=*/0) : nullptr;
}

bool Finish(void* rain) { return rain && engine::FinishDeferredSpawn(rain, FVector{}, FRotator{}); }

int32_t Left(void* rain) {
    int32_t n = -1;
    if (const uint8_t* const p = CounterOf(rain)) std::memcpy(&n, p, sizeof(n));
    return n;
}

bool SetLeft(void* rain, int32_t clumps) {
    uint8_t* const p = CounterOf(rain);
    if (p) std::memcpy(p, &clumps, sizeof(clumps));
    return p != nullptr;
}

bool WriteSkipSave(void* rain, bool on) {
    static reflection::BoolOffset s_skipSave{L"skipSave"};
    int32_t off = -1;
    uint8_t mask = 0;
    if (!rain || !s_skipSave.Of(rain, off, mask) || mask == 0) return false;
    uint8_t* const p = static_cast<uint8_t*>(rain) + off;
    *p = on ? static_cast<uint8_t>(*p | mask) : static_cast<uint8_t>(*p & ~mask);
    return true;
}

std::vector<void*> Live() {
    std::vector<void*> out;
    for (void* o : reflection::FindObjectsByClass(kClass))
        if (o && reflection::IsLive(o) && !reflection::NameStartsWith(reflection::NameOf(o), L"Default__")) out.push_back(o);
    return out;
}

}  // namespace ue_wrap::flesh_rain
