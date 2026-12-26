// coop/player/plate_lift.cpp -- see coop/player/plate_lift.h.

#include "coop/player/plate_lift.h"

#include "coop/dev/nameplate_drill.h"   // [dev] the drill's red arm
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_component.h"

#include <algorithm>

namespace coop::plate_lift {
namespace {

namespace E = ue_wrap::engine;

float g_nativeAbove = 0.f;   // Dr. Kel's mesh over his head bone, in the mesh's units
bool g_nativeRead = false;

// How much of the mesh a body wears stands over its head bone; the two numbers are given for the log.
bool ReadAbove(void* bodyComponent, float& top, float& bone) {
    return bodyComponent && E::ReadMeshBoundsTop(ue_wrap::puppet::GetComponentSkeletalMeshAsset(bodyComponent), top) &&
           E::ReadBoneRefHeight(bodyComponent, L"head", bone);
}

}  // namespace

void NoteNativeBody(void* bodyComponent) {
    if (g_nativeRead) return;
    float top = 0.f, bone = 0.f;
    if (!ReadAbove(bodyComponent, top, bone)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGW("plate_lift: the game's own body could not be measured -- every plate stands %.0f cm over the head", kBaseCm);
        }
        return;
    }
    g_nativeAbove = top - bone;
    g_nativeRead = true;
    UE_LOGI("plate_lift: the game's own body top=%.1f bone=%.1f, a skin's lift is counted from these", top, bone);
}

Worn Measure(void* bodyComponent, const std::string& skin) {
    float top = 0.f, bone = 0.f;
    ue_wrap::FVector scale{};
    if (!ReadAbove(bodyComponent, top, bone) || !E::TryGetComponentWorldScale(bodyComponent, scale) || !(scale.Z > 0.f)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGW("plate_lift: skin '%s' could not be measured -- its plate stands %.0f cm over the head", skin.c_str(), kBaseCm);
        }
        return {};
    }
    const Worn worn{top - bone, scale.Z};
    UE_LOGI("plate_lift: %s top=%.1f bone=%.1f lift=%.1f", skin.c_str(), top, bone, LiftCm(worn));
    return worn;
}

float LiftCm(const Worn& worn) {
    if (!g_nativeRead || worn.scale <= 0.f || coop::dev::nameplate_drill::RedLiftConstant()) return kBaseCm;
    const float lift = kBaseCm + (worn.above - g_nativeAbove) * worn.scale;
    return std::clamp(lift, kBaseCm, kMaxCm);
}

}  // namespace coop::plate_lift
