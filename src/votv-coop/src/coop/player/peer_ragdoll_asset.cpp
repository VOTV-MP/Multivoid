// coop/player/peer_ragdoll_asset.cpp -- see coop/player/peer_ragdoll_asset.h.
//
// The game's kerfurOmegaV1_Physics is unfit as cooked: its chest-pelvis joint has Pos1 (0, 11.83, 1.08) where (0, 0, 0)
// is right, no pair of jointed bodies has its collision off, and a joint may translate. Every other joint's cooked limits
// are soft 45-degree springs that overshoot on a heavy body, so each joint gets the anatomical angles of its bone kind
// (the ragdoll_joint_* rows) with hard limits, and every constraint's linear motion is locked. The loaded object is
// corrected in memory through reflection: no file is written and no game asset replaced. It is the game's object itself,
// not a duplicate (ue_wrap wraps no duplicate call), and nothing else reads the change.

#include "coop/player/peer_ragdoll_asset.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_physics_asset.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <wchar.h>

namespace coop::peer_ragdoll_asset {
namespace {

namespace PA = ue_wrap::engine::physics_asset;
namespace R = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr const wchar_t* kAssetPath = L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_Physics.kerfurOmegaV1_Physics";
constexpr int kConstraints = 16;
constexpr float kTolerance = 0.01f;
constexpr FVector kCookedPos1{0.f, 11.8305f, 1.0829f};
constexpr int kLimited = 1, kLocked = 2;  // EAngularConstraintMotion and ELinearConstraintMotion: 0 free, 1 limited, 2 locked

// The pin of this world's hold, and the last object the patch was written on (kept across worlds, only so the log can say
// "re-applied" for the same object and "patched" for a new one; it gates nothing).
ue_wrap::GcPin g_pin;
ue_wrap::CachedObjRef g_handled;
void* g_preparedWorld = nullptr;  // the world the pin was taken in: a comparison token, never dereferenced

bool Near(float a, float b) { return std::fabs(a - b) < kTolerance; }
bool Near(const FVector& a, const FVector& b) { return Near(a.X, b.X) && Near(a.Y, b.Y) && Near(a.Z, b.Z); }

// The one constraint whose frame 1 is on `child` and frame 2 on `parent`; -1 when none or several.
int FindJoint(const std::vector<PA::ConstraintInfo>& all, const wchar_t* child, const wchar_t* parent) {
    int hit = -1;
    for (size_t i = 0; i < all.size(); ++i) {
        if (::_wcsicmp(all[i].child.c_str(), child) != 0 || ::_wcsicmp(all[i].parent.c_str(), parent) != 0) continue;
        if (hit >= 0) return -1;
        hit = static_cast<int>(i);
    }
    return hit;
}

// A joint kind of the kerfur skeleton, named by its constraint's child bone: the rows its angles come from. A hinge takes
// one angle (the `swing1` row) on swing1, the probe's configuration (the logged frames put the bend about the frame's Z),
// and locks the other swing and the twist.
struct JointKind {
    const wchar_t* childPrefix;
    const char* name;
    bool hinge;
    const ::coop::config_registry::FloatRow* swing1;
    const ::coop::config_registry::FloatRow* swing2;
    const ::coop::config_registry::FloatRow* twist;
};

// The kind whose prefix the child bone's name starts with (case-insensitive); null for a bone no kind names. The toe is
// the kerfur's `wheels` bone, so its match stays the `wheels` prefix; the waist is the one joint whose child is the chest.
const JointKind* KindOf(const std::wstring& child) {
    static const JointKind kKinds[] = {
        {L"thigh", "hip", false,
         &::coop::config_registry::rows::ragdoll_joint_hip_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_hip_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_hip_twist_deg},
        {L"lowerLeg", "knee", true, &::coop::config_registry::rows::ragdoll_joint_knee_deg, nullptr, nullptr},
        {L"foot", "foot", false,
         &::coop::config_registry::rows::ragdoll_joint_foot_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_foot_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_foot_twist_deg},
        {L"chest", "waist", false,
         &::coop::config_registry::rows::ragdoll_joint_waist_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_waist_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_waist_twist_deg},
        {L"head", "neck", false,
         &::coop::config_registry::rows::ragdoll_joint_neck_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_neck_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_neck_twist_deg},
        {L"upperarm", "shoulder", false,
         &::coop::config_registry::rows::ragdoll_joint_shoulder_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_shoulder_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_shoulder_twist_deg},
        {L"forearm", "elbow", true, &::coop::config_registry::rows::ragdoll_joint_elbow_deg, nullptr, nullptr},
        {L"hand", "hand", false,
         &::coop::config_registry::rows::ragdoll_joint_hand_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_hand_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_hand_twist_deg},
        {L"wheels", "toe", false,
         &::coop::config_registry::rows::ragdoll_joint_toe_swing1_deg,
         &::coop::config_registry::rows::ragdoll_joint_toe_swing2_deg,
         &::coop::config_registry::rows::ragdoll_joint_toe_twist_deg},
    };
    for (const JointKind& k : kKinds) {
        if (::_wcsnicmp(child.c_str(), k.childPrefix, ::wcslen(k.childPrefix)) == 0) return &k;
    }
    return nullptr;
}

// The three angles and the three motions a kind's joint carries, from the rows as they read now.
struct Want {
    float swing1, swing2, twist;
    int swing1Motion, swing2Motion, twistMotion;
};

Want WantOf(const JointKind& k) {
    if (k.hinge) return {coop::config::ResolveFloat(*k.swing1), 0.f, 0.f, kLimited, kLocked, kLocked};
    return {coop::config::ResolveFloat(*k.swing1), coop::config::ResolveFloat(*k.swing2),
            coop::config::ResolveFloat(*k.twist), kLimited, kLimited, kLimited};
}

// Constraint `i` is as the patch leaves it: collision off, linear motion locked, both soft flags off and, for a joint a
// kind names, its kind's angles and motions. A joint no kind names keeps its cooked angles and is only made hard. This is
// the read-back after the writes, never a gate before them: a changed row must apply at the next world.
bool JointIsPatched(void* asset, int i, const PA::ConstraintInfo& c, std::string& why) {
    PA::LinearLimits lin;
    PA::AngularLimits ang;
    if (!c.disableCollision) { why = "collision is not off"; return false; }
    if (!PA::ReadLinearLimits(asset, i, lin) || !PA::ReadAngularLimits(asset, i, ang)) { why = "limits did not read"; return false; }
    if (lin.xMotion != kLocked || lin.yMotion != kLocked || lin.zMotion != kLocked) { why = "linear motion is not locked"; return false; }
    if (ang.coneSoft != 0 || ang.twistSoft != 0) { why = "a limit is soft"; return false; }
    if (const JointKind* kind = KindOf(c.child)) {
        const Want w = WantOf(*kind);
        if (!Near(ang.swing1, w.swing1) || !Near(ang.swing2, w.swing2) || !Near(ang.twist, w.twist) ||
            ang.swing1Motion != w.swing1Motion || ang.swing2Motion != w.swing2Motion || ang.twistMotion != w.twistMotion) {
            why = std::string("the ") + kind->name + " angles are not the rows' angles";
            return false;
        }
    }
    return true;
}

// Every constraint of the asset, read; false names the one that did not.
bool ReadAll(void* asset, std::vector<PA::ConstraintInfo>& all, std::string& why) {
    all.assign(static_cast<size_t>(kConstraints), PA::ConstraintInfo{});
    for (int i = 0; i < kConstraints; ++i) {
        if (!PA::ReadConstraint(asset, i, all[static_cast<size_t>(i)])) {
            why = "constraint #" + std::to_string(i) + " did not read";
            return false;
        }
    }
    return true;
}

// Whether the asset is one the patch may write on: 16 constraints, the chest<-pelvis and head<-chest joints there once, and
// chest<-pelvis Pos1 either the cooked value or zero (the patch's own, left by an earlier world). Anything else is a
// refusal that names its reason; nothing is written. `all` and `pc` (the chest-pelvis joint) are filled for the patch.
bool Accepts(void* asset, std::vector<PA::ConstraintInfo>& all, int& pc, std::string& why) {
    const int n = PA::ConstraintCount(asset);
    if (n != kConstraints) {
        why = "it has " + std::to_string(n) + " constraints, not " + std::to_string(kConstraints);
        return false;
    }
    if (!ReadAll(asset, all, why)) return false;
    pc = FindJoint(all, L"chest", L"pelvis");
    if (pc < 0 || FindJoint(all, L"head", L"chest") < 0) {
        why = "the chest<-pelvis or the head<-chest joint is not there once";
        return false;
    }
    const FVector pos1 = all[static_cast<size_t>(pc)].pos1;
    if (Near(pos1, kCookedPos1) || Near(pos1, FVector{})) return true;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "chest<-pelvis Pos1 is (%.4f, %.4f, %.4f), neither the cooked nor the patched value", pos1.X,
                  pos1.Y, pos1.Z);
    why = buf;
    return false;
}

// Every joint reads back as the patch leaves it (the constraints are read again).
bool Verify(void* asset, std::vector<PA::ConstraintInfo>& all, std::string& why) {
    if (!ReadAll(asset, all, why)) return false;
    for (int i = 0; i < kConstraints; ++i) {
        std::string joint;
        if (!JointIsPatched(asset, i, all[static_cast<size_t>(i)], joint)) {
            why = "joint #" + std::to_string(i) + ": " + joint;
            return false;
        }
    }
    return true;
}

// The corrections, on the loaded object, written whole from the rows as they read now whatever form the asset is in;
// false when a write did not take. A refusal by Accepts came first, so a failure here is a write the engine rejected.
bool Patch(void* asset, const std::vector<PA::ConstraintInfo>& all, int pc) {
    if (!PA::WritePos1(asset, pc, FVector{})) return false;
    for (int i = 0; i < kConstraints; ++i) {
        if (!PA::WriteDisableCollision(asset, i, true)) return false;
        if (!PA::WriteLinearMotions(asset, i, kLocked, kLocked, kLocked)) return false;
        if (!PA::WriteSoftFlags(asset, i, false)) return false;
        const JointKind* kind = KindOf(all[static_cast<size_t>(i)].child);
        if (!kind) continue;
        const Want w = WantOf(*kind);
        if (!PA::WriteSwingTwistDegrees(asset, i, w.swing1, w.swing2, w.twist) ||
            !PA::WriteAngularMotions(asset, i, w.swing1Motion, w.swing2Motion, w.twistMotion))
            return false;
    }
    return true;
}

// A change INTO another world ends the hold: the pin is released, so Prepared answers null until that world's
// PrepareForSession writes the rows again (the object may outlive the world, patched). A change to an unknown world (the
// travel's null) or to the world the pin was taken in releases nothing. Loads nothing.
void OnWorldChange() noexcept {
    void* const now = ue_wrap::world_identity::CurrentWorld();
    if (!now || now == g_preparedWorld) return;
    g_pin.Release();
    g_preparedWorld = nullptr;
}

// The rows a rise reads. Resolved by the first caller and again at each row's change notification (a set, the host's value
// arriving, the session ending), which the config module delivers on the game thread; the readers are on it too.
FollowRows g_follow{};
bool g_plush = false;
bool g_rowsHeld = false;

void ResolveRows() {
    using ::coop::config::ResolveInt;
    using namespace ::coop::config_registry;
    g_follow.tauS = static_cast<float>(ResolveInt(rows::ragdoll_follow_tau_ms)) / 1000.f;
    g_follow.maxCms = static_cast<float>(ResolveInt(rows::ragdoll_follow_max_cms));
    g_follow.deadCm = static_cast<float>(ResolveInt(rows::ragdoll_follow_dead_cm));
    g_follow.deadCms = static_cast<float>(ResolveInt(rows::ragdoll_follow_dead_cms));
    g_follow.wakeCm = static_cast<float>(ResolveInt(rows::ragdoll_follow_wake_cm));
    g_follow.restCms = static_cast<float>(ResolveInt(rows::ragdoll_follow_rest_cms));
    g_follow.restMs = static_cast<uint64_t>(ResolveInt(rows::ragdoll_follow_rest_ms));
    g_follow.warpCm = static_cast<float>(ResolveInt(rows::ragdoll_follow_warp_cm));
    g_plush = ::coop::config::ResolveFlag(rows::world_ragdoll_plush);
}

// Subscribed before the first read, so a set in between is delivered.
void HoldRows() {
    if (g_rowsHeld) return;
    g_rowsHeld = true;
    using namespace ::coop::config_registry;
    for (const ::coop::config_registry::IntRow* row :
         {&rows::ragdoll_follow_tau_ms, &rows::ragdoll_follow_max_cms, &rows::ragdoll_follow_dead_cm,
          &rows::ragdoll_follow_dead_cms, &rows::ragdoll_follow_wake_cm, &rows::ragdoll_follow_rest_cms,
          &rows::ragdoll_follow_rest_ms, &rows::ragdoll_follow_warp_cm})
        ::coop::config::Subscribe(*row, &ResolveRows);
    ::coop::config::Subscribe(rows::world_ragdoll_plush, &ResolveRows);
    ResolveRows();
}

// What the first call of the process does: hear about world changes and hold the rows.
void Boot() {
    static bool done = false;
    if (done) return;
    done = true;
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange, "peer_ragdoll_asset");
    HoldRows();
}

}  // namespace

const FollowRows& FollowTuning() {
    HoldRows();
    return g_follow;
}

bool PlushStyle() {
    HoldRows();
    return g_plush;
}

void PrepareForSession() {
    Boot();
    if (Prepared()) return;  // this object was handled and is still held
    void* asset = ue_wrap::asset_load::LoadObjectByPath(kAssetPath);
    if (!asset) {
        UE_LOGE("peer_ragdoll_asset: the physics asset did not load (%ls): a fallen peer will stand", kAssetPath);
        return;
    }
    std::vector<PA::ConstraintInfo> all;
    int pc = -1;
    std::string why;
    if (!Accepts(asset, all, pc, why)) {
        UE_LOGE("peer_ragdoll_asset: %ls REFUSED, a game update may have changed it: %s; a fallen peer will stand",
                R::ToString(R::NameOf(asset)).c_str(), why.c_str());
        return;
    }
    int named = 0;
    for (const PA::ConstraintInfo& c : all) named += KindOf(c.child) ? 1 : 0;
    const bool again = g_handled.Get() == asset;
    if (!Patch(asset, all, pc) || !Verify(asset, all, why)) {
        UE_LOGE("peer_ragdoll_asset: %ls patch did not take (%s); a fallen peer will stand",
                R::ToString(R::NameOf(asset)).c_str(), why.empty() ? "a write failed" : why.c_str());
        return;
    }
    if (!g_pin.Pin(asset)) {
        UE_LOGE("peer_ragdoll_asset: %ls could not be pinned; a fallen peer will stand", R::ToString(R::NameOf(asset)).c_str());
        return;
    }
    g_handled.Set(asset);
    g_preparedWorld = ue_wrap::world_identity::CurrentWorld();
    UE_LOGI("peer_ragdoll_asset: %ls %s: chest<-pelvis #%d Pos1 zero, collision off, linear locked, hard limits (%d joints by "
            "kind, %d keep their cooked angles), hinge on swing1",
            R::ToString(R::NameOf(asset)).c_str(), again ? "re-applied from the rows" : "patched in place", pc, named,
            static_cast<int>(all.size()) - named);
}

void* Prepared() {
    void* const asset = g_handled.Get();
    return (asset && g_pin.Raw() == asset) ? asset : nullptr;
}

}  // namespace coop::peer_ragdoll_asset
