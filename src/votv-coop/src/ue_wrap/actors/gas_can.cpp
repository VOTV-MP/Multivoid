// ue_wrap/actors/gas_can.cpp -- see ue_wrap/actors/gas_can.h.

#include "ue_wrap/actors/gas_can.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace ue_wrap::gas_can {

namespace R = reflection;

bool ReadAmount(void* can, float& amount) {
    static R::InstanceOffset sAmount{L"amount"};
    if (!can || !R::IsLive(can)) return false;
    const int32_t off = sAmount.Of(can);
    if (off < 0) return false;
    float v = 0.f;
    std::memcpy(&v, static_cast<const uint8_t*>(can) + off, sizeof(v));
    if (!std::isfinite(v)) return false;
    amount = v;
    return true;
}

bool ReadMaxFuel(void* can, float& maxFuel) {
    static R::InstanceOffset sMax{L"maxFuel"};
    if (!can || !R::IsLive(can)) return false;
    const int32_t off = sMax.Of(can);
    if (off < 0) return false;
    float v = 0.f;
    std::memcpy(&v, static_cast<const uint8_t*>(can) + off, sizeof(v));
    if (!std::isfinite(v)) return false;
    maxFuel = v;
    return true;
}

bool WriteAmount(void* can, float amount) {
    static R::InstanceOffset sAmount{L"amount"};
    float before = 0.f;
    if (!ReadAmount(can, before)) return false;
    const int32_t off = sAmount.Of(can);
    std::memcpy(static_cast<uint8_t*>(can) + off, &amount, sizeof(amount));
    return true;
}

bool CallGetFuel(void* can, float currentFuel, float maxFuel, float& taken) {
    float before = 0.f;
    if (!ReadAmount(can, before)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(can), L"getFuel");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !f.Set<float>(L"currentFuel", currentFuel) || !f.Set<float>(L"maxFuel", maxFuel) || !Call(can, f))
        return false;
    float after = 0.f;
    if (!ReadAmount(can, after)) return false;
    taken = before - after;
    return true;
}

}  // namespace ue_wrap::gas_can
