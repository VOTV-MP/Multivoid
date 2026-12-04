// coop/props/prop_verb_scuba_mask.cpp -- the prop verb lane's scuba mask (prop_equipment_scuba_C, and its subclasses).
//
// A scuba mask's tank: `fuel` 0 or more while it holds one, -1 without; init shows the mask with or without it. A tank used
// on it (coop/props/prop_act_usedon) or taken off fills or empties it on the host, and the core's sweep names it: whether it
// holds a tank, and the tank's fuel in hundredths. A client's copy takes the fuel and runs its own init when it moved. No
// verb: a client's tank or action is asked by its own lanes.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N = coop::net;

constexpr const wchar_t* kMask = L"prop_equipment_scuba_C";
constexpr const wchar_t* kClasses[] = {kMask, nullptr};
constexpr uint8_t kKindScuba = 24;
constexpr uint8_t kHasTank = 1;
// The fuel a tank may hold, in hundredths: prop_act_usedon's bound on the fuel a client says its tank holds (100000).
constexpr int32_t kFuelMax = 10000000;

uint8_t KindOf(void* prop) { return IsKind(prop, kMask) ? kKindScuba : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindScuba; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    // Whether it holds a tank, and the tank's fuel in hundredths.
    const float* const f = FloatAt(prop, L"fuel");
    const float fuel = f ? *f : -1.f;
    p.flags = fuel >= 0.f ? kHasTank : 0;
    p.value = fuel >= 0.f ? static_cast<int32_t>(fuel * 100.f) : -1;
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: init is its look either way*/) {
    float* const f = FloatAt(prop, L"fuel");
    const float fuel = (p.flags & kHasTank) != 0 ? static_cast<float>(p.value) / 100.f : -1.f;
    if (!f || *f == fuel) return;
    *f = fuel;
    Run0(prop, L"init");
}

// A tank's fuel, or no tank and -1.
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0 || p.flags > kHasTank) return false;
    return p.flags == kHasTank ? p.value >= 0 && p.value <= kFuelMax : p.value == -1;
}

}  // namespace

const Family kScubaMask{.name = L"the scuba mask",
                        .classes = kClasses,
                        .kindOf = &KindOf,
                        .ownsKind = &OwnsKind,
                        .read = &Read,
                        .write = &Write,
                        .valid = &Valid,
                        .swept = true,
                        .flagsOnly = true};

}  // namespace coop::prop_verb_sync::internal
