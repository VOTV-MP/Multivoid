// ue_wrap/actors/church.cpp -- see ue_wrap/actors/church.h.

#include "ue_wrap/actors/church.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

namespace ue_wrap::church {
namespace {

namespace R = reflection;

bool Fields(void* church, int32_t& angryOff, uint8_t& angryMask, int32_t& harvestsOff) {
    if (!church || !R::IsLive(church)) return false;
    void* const cls = R::ClassOf(church);
    harvestsOff = R::FindPropertyOffset(cls, L"harvests");
    return harvestsOff >= 0 && R::FindBoolProperty(cls, L"angry", angryOff, angryMask) && angryOff >= 0;
}

}  // namespace

void* Find() {
    for (void* o : R::FindObjectsByClass(L"outsideChurch_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return o;
    return nullptr;
}

bool Read(void* church, bool& angry, int32_t& harvests) {
    int32_t ao = -1, ho = -1;
    uint8_t am = 0;
    if (!Fields(church, ao, am, ho)) return false;
    angry = (static_cast<const uint8_t*>(church)[ao] & am) != 0;
    harvests = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(church) + ho);
    return true;
}

bool WriteAndShow(void* church, bool angry, int32_t harvests) {
    int32_t ao = -1, ho = -1;
    uint8_t am = 0;
    if (!Fields(church, ao, am, ho)) return false;
    uint8_t* const base = static_cast<uint8_t*>(church);
    base[ao] = static_cast<uint8_t>(angry ? (base[ao] | am) : (base[ao] & ~am));
    *reinterpret_cast<int32_t*>(base + ho) = harvests;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(church), L"updEyes"));
    return f.valid() && Call(church, f);
}

}  // namespace ue_wrap::church
