// ue_wrap/actors/church.cpp -- see ue_wrap/actors/church.h.

#include "ue_wrap/actors/church.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

namespace ue_wrap::church {
namespace {

namespace R = reflection;

bool Fields(void* church, int32_t& angryOff, uint8_t& angryMask, int32_t& harvestsOff) {
    if (!church || !R::IsLive(church)) return false;
    void* const cls = R::ClassOf(church);
    harvestsOff = R::FindPropertyOffset(cls, L"harvests");
    return harvestsOff >= 0 && R::FindBoolProperty(cls, L"angry", angryOff, angryMask) && angryOff >= 0;
}

bool CallNoArgs(void* church, const wchar_t* function) {
    if (!church || !R::IsLive(church)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(church), function));
    return f.valid() && Call(church, f);
}

}  // namespace

void* Find() { return world_singleton::Find(L"outsideChurch_C"); }

bool Read(void* church, bool& angry, int32_t& harvests) {
    int32_t ao = -1, ho = -1;
    uint8_t am = 0;
    if (!Fields(church, ao, am, ho)) return false;
    angry = (static_cast<const uint8_t*>(church)[ao] & am) != 0;
    harvests = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(church) + ho);
    return true;
}

bool Write(void* church, bool angry, int32_t harvests) {
    int32_t ao = -1, ho = -1;
    uint8_t am = 0;
    if (!Fields(church, ao, am, ho)) return false;
    uint8_t* const base = static_cast<uint8_t*>(church);
    base[ao] = static_cast<uint8_t>(angry ? (base[ao] | am) : (base[ao] & ~am));
    *reinterpret_cast<int32_t*>(base + ho) = harvests;
    return true;
}

bool ShowEyes(void* church) { return CallNoArgs(church, L"updEyes"); }

bool CallHarvestedHerb(void* church) { return CallNoArgs(church, L"harvestedHerb"); }

bool CallLightningStrike(void* church) { return CallNoArgs(church, L"lightningStrike"); }

bool ReadStriked(void* church, bool& striked) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!church || !R::IsLive(church) || !R::FindBoolProperty(R::ClassOf(church), L"striked", off, mask) || off < 0)
        return false;
    striked = (static_cast<const uint8_t*>(church)[off] & mask) != 0;
    return true;
}

// outsideChurch's harvest plays PlaySound2D(forestScream1_Cue, volume 0.5, pitch 0, UI).
bool PlayScream(void* worldContext) {
    constexpr const wchar_t* kPath = L"/Game/audio/ambience/forestScream1_Cue.forestScream1_Cue";
    void* scream = engine::FindSound(std::wstring(L"SoundCue ") + kPath);
    if (!scream) scream = asset_load::LoadObjectByPath(kPath);
    if (!scream || !worldContext) return false;
    engine::PlaySound2D(worldContext, scream, 0.5f, 0.f, 0.f, true);
    return true;
}

}  // namespace ue_wrap::church
