// coop/dev/ragdoll_body_drill_outfit.cpp -- the skin arm's judge of a skin's outfit (kerfur_maid's dress): one on each of
// the body's two meshes, posed by it, with its shadow, drawn for the same players, and hidden while it is.

#include "ragdoll_body_drill_detail.h"

#include "coop/player/skin_effects.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_pose_follower.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cmath>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;

constexpr float kPoseCm = 3.f;

bool Drawn(void* component) {
    bool visible = false, hidden = true;
    return E::ReadComponentVisible(component, visible) && E::ReadComponentHiddenInGame(component, hidden) && visible && !hidden;
}

}  // namespace

bool JudgeOutfit(void* body, const std::string& skin, const char* when) {
    if (skin != "kerfur_maid") return true;
    const auto outfits = coop::skin_effects::OutfitsOf(body);
    void* const meshes[2] = {ue_wrap::puppet::GetMeshPlayerVisibleComponent(body), ue_wrap::puppet::GetNativeBodyMeshComponent(body)};
    constexpr const char* kMesh[2] = {"own-eyes mesh", "whole mesh"};
    for (int i = 0; i < 2; ++i) {
        void* const outfit = outfits[static_cast<size_t>(i)];
        void* const mesh = meshes[i];
        if (!outfit) {
            Fail("%s: the maid wears no dress on the %s", when, kMesh[i]);
            return false;
        }
        bool ownerNo1 = false, ownerOnly1 = false, ownerNo2 = false, ownerOnly2 = false;
        if (!E::ReadSight(outfit, ownerNo1, ownerOnly1) || !E::ReadSight(mesh, ownerNo2, ownerOnly2)) {
            Invalid("%s: whom the dress or the body is drawn for did not read", when);
            return false;
        }
        if (ownerNo1 != ownerNo2 || ownerOnly1 != ownerOnly2) {
            Fail("%s: the dress and the %s are not drawn for the same players (not the owner %d, %d; only the owner %d, %d)", when, kMesh[i],
                 ownerNo1, ownerNo2, ownerOnly1, ownerOnly2);
            return false;
        }
        const bool drawn = Drawn(mesh);
        if (Drawn(outfit) != drawn) {
            Fail("%s: the dress is %s while the %s is %s", when, drawn ? "hidden" : "drawn", kMesh[i], drawn ? "drawn" : "hidden");
            return false;
        }
        if (!drawn) {
            Fact("%s: outfit ok, hidden with the %s", when, kMesh[i]);
            continue;
        }
        if (E::GetComponentAttachParent(outfit) != mesh) {
            Fail("%s: the dress is not on the %s", when, kMesh[i]);
            return false;
        }
        float worst = 0.f;
        for (const wchar_t* bone : {L"pelvis", L"head", L"forearm_L", L"lowerLeg_R"}) {
            ue_wrap::FVector a{}, b{};
            if (!E::GetBoneWorldLocationByName(outfit, bone, a) || !E::GetBoneWorldLocationByName(mesh, bone, b)) {
                Invalid("%s: a bone of the dress or the body did not read", when);
                return false;
            }
            worst = std::fmax(worst, std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z)));
        }
        if (worst > kPoseCm) {
            Fail("%s: the dress stands %.0f cm off the pose of the %s (max %.0f)", when, static_cast<double>(worst), kMesh[i],
                 static_cast<double>(kPoseCm));
            return false;
        }
        bool c1 = false, d1 = false, h1 = false, c2 = true, d2 = false, h2 = true;
        if (!E::ReadComponentShadowFlags(outfit, c1, d1, h1) || !E::ReadComponentShadowFlags(mesh, c2, d2, h2) || c1 != c2 || h1 != h2) {
            Fail("%s: the dress's shadow (cast %d, hidden %d) is not that of the %s (%d, %d)", when, c1, h1, kMesh[i], c2, h2);
            return false;
        }
        Fact("%s: outfit ok on the %s, %.1f cm off the pose, shadow cast %d hidden %d", when, kMesh[i], static_cast<double>(worst), c1, h1);
    }
    return true;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
