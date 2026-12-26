// ue_wrap/actors/gun_thief.cpp -- see ue_wrap/actors/gun_thief.h.

#include "ue_wrap/actors/gun_thief.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>

namespace ue_wrap::gun_thief {
namespace {

namespace R = ue_wrap::reflection;

UE_FACT_FN(kRowGraph, "gun_thief_host", L"npc_arirGunStealer_C", L"ExecuteUbergraph_npc_arirGunStealer", Declared);
UE_FACT_FN(kRowArrived, "gun_thief_host", L"npc_arirGunStealer_C", L"OnSuccess_3CCFF14347C8B0EAFFB3D383433092FC",
           Declared);
UE_FACT_FN(kRowGaveUp, "gun_thief_host", L"npc_arirGunStealer_C", L"OnFail_3CCFF14347C8B0EAFFB3D383433092FC",
           Declared);
UE_FACT_FN(kRowEnd, "rows_drill", L"npc_arirGunStealer_C", L"OnSuccess_27D078384BE1E41137DBB6919F3DC7A3", Declared);

R::InstanceOffset g_gun{L"arirGun"};
R::InstanceOffset g_sphere{L"punchSphere"};
R::BoolOffset     g_slapped{L"slapped"};

// One of the walk's delegates, told success (0, the engine's path following result) as its parameter.
bool Told(void* thief, const ue_wrap::facts::Function& row) {
    const ue_wrap::facts::Resolved fn = thief ? ue_wrap::facts::Resolve(row) : ue_wrap::facts::Resolved{};
    if (!fn) return false;
    ParamFrame f(fn.Fn());
    return f.valid() && f.Set<uint8_t>(L"MovementResult", 0) && Call(thief, f);
}

}  // namespace

const ue_wrap::facts::Function& GraphRow() { return kRowGraph; }

bool IsGun(void* actor) {
    void* cls = actor ? R::FindClass(L"prop_arirGun_C") : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1);
}

bool ReadGun(void* thief, void*& gun) {
    const int32_t off = thief ? g_gun.Of(thief) : -1;
    if (off < 0) return false;
    std::memcpy(&gun, static_cast<const uint8_t*>(thief) + off, sizeof(gun));
    return true;
}

bool WriteGun(void* thief, void* gun) {
    const int32_t off = thief ? g_gun.Of(thief) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(thief) + off, &gun, sizeof(gun));
    return true;
}

bool ReadSlapped(void* thief, bool& slapped) {
    int32_t byte = 0;
    uint8_t mask = 0;
    if (!thief || !g_slapped.Of(thief, byte, mask)) return false;
    slapped = (static_cast<const uint8_t*>(thief)[byte] & mask) != 0;
    return true;
}

int32_t WithinFists(void* thief, void** out, int32_t maxOut) {
    const int32_t off = thief ? g_sphere.Of(thief) : -1;
    if (off < 0) return 0;
    void* sphere = nullptr;
    std::memcpy(&sphere, static_cast<const uint8_t*>(thief) + off, sizeof(sphere));
    void* const fn = sphere ? R::FindDispatchFunctionCached(R::ClassOf(sphere), L"GetOverlappingActors") : nullptr;
    if (!fn) return 0;
    ParamFrame f(fn);  // no class filter
    if (!f.valid() || !Call(sphere, f)) return 0;
    struct Array { void** data; int32_t num, max; } found{};
    if (!f.GetRaw(L"OverlappingActors", &found, sizeof(found))) return 0;
    int32_t count = 0;
    for (int32_t i = 0; found.data && i < found.num && count < maxOut; ++i)
        if (found.data[i]) out[count++] = found.data[i];
    if (found.data) R::EngineFree(found.data);  // the engine allocated the out array
    return count;
}

bool Arrived(void* thief) { return Told(thief, kRowArrived); }
bool GaveUp(void* thief) { return Told(thief, kRowGaveUp); }
bool End(void* thief) { return Told(thief, kRowEnd); }

}  // namespace ue_wrap::gun_thief
