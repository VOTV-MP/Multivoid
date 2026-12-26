// ue_wrap/engine/engine_bones.cpp -- skeletal mesh bone queries. The public API is
// ue_wrap/engine/engine_bones.h; this TU implements the bone-related functions in
// `namespace ue_wrap::engine`.
//
// Read by the remote-player nameplate and the local hand-item measure (both the `head` bone), the
// puppet's head and neck rotations, the wisp's `playerGrab` bone, skin_effects' `rootKerfur` step
// burst, the ragdoll spawn probe and the ragdoll acceptance arms.

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

void* g_numBonesFn = nullptr, *g_boneNameFn = nullptr, *g_socketLocFn = nullptr;

bool ResolveBoneFns() {
    // All-resolved latch FIRST: UFunctions are process-lifetime, so they are resolved once and a later
    // call looks nothing up.
    if (g_numBonesFn && g_boneNameFn && g_socketLocFn) return true;
    if (void* sk = R::FindClass(P::name::SkinnedMeshComponentClass)) {
        if (!g_numBonesFn) g_numBonesFn = R::FindFunction(sk, P::name::GetNumBonesFn);
        if (!g_boneNameFn) g_boneNameFn = R::FindFunction(sk, P::name::GetBoneNameFn);
    }
    if (void* sc = R::FindClass(P::name::SceneComponentClass)) {
        if (!g_socketLocFn) g_socketLocFn = R::FindFunction(sc, P::name::GetSocketLocationFn);
    }
    return g_numBonesFn && g_boneNameFn && g_socketLocFn;
}

// `v` turned by the unit quaternion (x, y, z, w): v + w * u + q x u, with u = 2 q x v.
FVector Turned(float x, float y, float z, float w, const FVector& v) {
    const float ux = 2.f * (y * v.Z - z * v.Y), uy = 2.f * (z * v.X - x * v.Z), uz = 2.f * (x * v.Y - y * v.X);
    return {v.X + w * ux + (y * uz - z * uy), v.Y + w * uy + (z * ux - x * uz), v.Z + w * uz + (x * uy - y * ux)};
}

// ---- bone-graph cache (CollectSkeletonBonePoints) ---------------------------------
// The graph (bone FNames + parent links) is constant per skeleton asset; only positions
// change per frame. Cache it per component so a repeated read pays N GetSocketLocation
// calls, not N*(name+parent) enumerations. Keyed by comp pointer + bone count: a recycled
// pointer with a DIFFERENT skeleton almost surely differs in count and rebuilds; a same-
// count recycle re-resolves identical names for the only skeleton this is used on (the
// player-body rig) -- dev-diagnostic tolerance, documented here.
struct BoneGraphCache {
    int32_t n = 0;
    std::vector<std::array<uint8_t, 8>> names;  // per-bone FName bytes (the socket-loc key)
    std::vector<int32_t> parent;                // per-bone parent index, -1 = root
};
std::unordered_map<void*, BoneGraphCache> g_boneGraphs;  // game-thread only (like all of this TU)

bool BuildBoneGraph_(void* comp, int32_t n, BoneGraphCache& out) {
    // GetParentBone lives on USkinnedMeshComponent (runtime parent-chain: FName -> FName).
    static void* s_parentFn = nullptr;
    if (!s_parentFn) {
        if (void* sk = R::FindClass(P::name::SkinnedMeshComponentClass))
            s_parentFn = R::FindFunction(sk, L"GetParentBone");
    }
    if (!s_parentFn) return false;
    out.n = n;
    out.names.assign(static_cast<size_t>(n), {});
    out.parent.assign(static_cast<size_t>(n), -1);
    for (int32_t i = 0; i < n; ++i) {
        ParamFrame nf(g_boneNameFn);
        nf.Set<int32_t>(L"BoneIndex", i);
        if (!Call(comp, nf)) return false;
        nf.GetRaw(L"ReturnValue", out.names[static_cast<size_t>(i)].data(), 8);
    }
    for (int32_t i = 0; i < n; ++i) {
        ParamFrame pf(s_parentFn);
        pf.SetRaw(L"BoneName", out.names[static_cast<size_t>(i)].data(), 8);
        if (!Call(comp, pf)) continue;  // root/unresolved -> stays -1
        uint8_t pn[8] = {};
        pf.GetRaw(L"ReturnValue", pn, sizeof(pn));
        for (int32_t j = 0; j < n; ++j) {
            if (std::memcmp(pn, out.names[static_cast<size_t>(j)].data(), 8) == 0) {
                if (j != i) out.parent[static_cast<size_t>(i)] = j;
                break;
            }
        }
    }
    return true;
}

}  // namespace

bool GetLowestBoneWorldZ(void* skelMeshComp, float& outZ) {
    if (!skelMeshComp || !ResolveBoneFns()) return false;
    int32_t n = 0;
    { ParamFrame f(g_numBonesFn); if (Call(skelMeshComp, f)) n = f.Get<int32_t>(L"ReturnValue"); }
    if (n <= 0) return false;
    float minZ = 1.0e9f;
    bool any = false;
    std::wstring lowestName;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t name[8] = {};
        { ParamFrame nf(g_boneNameFn); nf.Set<int32_t>(L"BoneIndex", i);
          if (!Call(skelMeshComp, nf)) continue;
          nf.GetRaw(L"ReturnValue", name, sizeof(name)); }
        ParamFrame lf(g_socketLocFn);
        lf.SetRaw(L"InSocketName", name, sizeof(name));
        if (!Call(skelMeshComp, lf)) continue;
        const FVector loc = lf.Get<FVector>(L"ReturnValue");
        if (!any || loc.Z < minZ) {
            minZ = loc.Z;
            lowestName = R::ToString(*reinterpret_cast<const R::FName*>(name));
            any = true;
        }
    }
    if (!any) return false;
    UE_LOGI("engine: lowest bone on mesh comp %p = '%ls' world Z=%.2f", skelMeshComp, lowestName.c_str(), minZ);
    outZ = minZ;
    return true;
}

int CollectSkeletonBonePoints(void* skelMeshComp, std::vector<BonePoint>& out) {
    out.clear();
    if (!skelMeshComp || !ResolveBoneFns()) return 0;
    int32_t n = 0;
    { ParamFrame f(g_numBonesFn); if (Call(skelMeshComp, f)) n = f.Get<int32_t>(L"ReturnValue"); }
    if (n <= 0) return 0;
    // Eviction valve: ragdoll bodies churn per episode and entries are keyed by comp pointer --
    // clear the whole map past a small bound (the next Collect rebuilds one graph; dead keys are
    // never dereferenced, this only caps growth).
    if (g_boneGraphs.size() > 32) g_boneGraphs.clear();
    BoneGraphCache& cache = g_boneGraphs[skelMeshComp];
    if (cache.n != n) {
        if (!BuildBoneGraph_(skelMeshComp, n, cache)) { g_boneGraphs.erase(skelMeshComp); return 0; }
    }
    out.reserve(static_cast<size_t>(n));
    for (int32_t i = 0; i < n; ++i) {
        ParamFrame lf(g_socketLocFn);
        lf.SetRaw(L"InSocketName", cache.names[static_cast<size_t>(i)].data(), 8);
        if (!Call(skelMeshComp, lf)) { out.clear(); return 0; }  // all-or-nothing: parent
                                                                 // indices reference the FULL array
        out.push_back(BonePoint{lf.Get<FVector>(L"ReturnValue"), cache.parent[static_cast<size_t>(i)]});
    }
    return static_cast<int>(out.size());
}

bool GetBoneWorldLocationByName(void* skelMeshComp, const wchar_t* boneName, FVector& outLoc) {
    // The HOT-PATH-SAFE by-name variant: ONE GetSocketLocation dispatch per call. The
    // bone FName comes from the global name table (the native constructor, cached per
    // distinct name below -- 'head' etc. are single GNames entries shared by every
    // mesh), NOT from a skeleton enumeration, which would walk the whole skeleton
    // per call. NOTE:
    // GetSocketLocation silently falls back to the COMPONENT transform when the mesh
    // has no such bone -- for HUD/audio anchors that "still glued to the mesh"
    // fallback is desirable. Returns false only when resolution fails outright.
    // Game thread only (like all of this TU -- the name cache is unsynchronized).
    if (!skelMeshComp || !boneName || !ResolveBoneFns()) return false;
    static std::unordered_map<std::wstring, R::FName> sNames;
    R::FName fn{};
    auto it = sNames.find(boneName);
    if (it != sNames.end()) {
        fn = it->second;
    } else {
        fn = ue_wrap::fname_utils::StringToFName(boneName);
        if (fn.ComparisonIndex == 0 && fn.Number == 0) return false;  // the name could not be made
        sNames.emplace(boneName, fn);
    }
    return GetBoneWorldLocation(skelMeshComp, fn, outLoc);
}

bool GetBoneWorldLocation(void* skelMeshComp, const R::FName& bone, FVector& outLoc) {
    if (!skelMeshComp || !ResolveBoneFns()) return false;
    ParamFrame lf(g_socketLocFn);
    lf.SetRaw(L"InSocketName", &bone, sizeof(bone));
    if (!Call(skelMeshComp, lf)) return false;
    outLoc = lf.Get<FVector>(L"ReturnValue");
    return true;
}

bool ReadBoneRefHeight(void* comp, const wchar_t* boneName, float& z) {
    static void* s_socketFn = nullptr, *s_deltaFn = nullptr, *s_indexFn = nullptr;
    if (!s_socketFn) {
        if (void* sc = R::FindClass(P::name::SceneComponentClass)) s_socketFn = R::FindFunction(sc, L"GetSocketTransform");
    }
    if (!s_deltaFn) {
        if (void* sk = R::FindClass(P::name::SkinnedMeshComponentClass))
            s_deltaFn = R::FindFunction(sk, L"GetDeltaTransformFromRefPose");
    }
    if (!s_indexFn) {
        if (void* sk = R::FindClass(P::name::SkinnedMeshComponentClass)) s_indexFn = R::FindFunction(sk, L"GetBoneIndex");
    }
    R::FName bone{}, noBone{};
    if (!comp || !s_socketFn || !s_deltaFn || !s_indexFn || !InternBoneName(boneName, bone) ||
        !InternBoneName(L"multivoid_no_bone", noBone))
        return false;
    // A mesh without the bone would answer both reads below for the component itself.
    ParamFrame xf(s_indexFn);
    xf.SetRaw(L"BoneName", &bone, sizeof(bone));
    if (!Call(comp, xf) || xf.Get<int32_t>(L"ReturnValue") < 0) return false;
    ParamFrame sf(s_socketFn);   // TransformSpace stays 0, RTS_World
    sf.SetRaw(L"InSocketName", &bone, sizeof(bone));
    ParamFrame df(s_deltaFn);
    df.SetRaw(L"BoneName", &bone, sizeof(bone));
    df.SetRaw(L"BaseName", &noBone, sizeof(noBone));
    if (!Call(comp, sf) || !Call(comp, df)) return false;
    const FTransform world = sf.Get<FTransform>(L"ReturnValue"), delta = df.Get<FTransform>(L"ReturnValue");
    if (std::fabs(delta.SX) < 1e-4f || std::fabs(delta.SY) < 1e-4f || std::fabs(delta.SZ) < 1e-4f) return false;
    // The delta takes a point of the bone as it stands in the reference pose to its place in that pose's frame; the point it
    // takes to the origin is where the reference bone's origin lies in the bone's own frame.
    FVector at = Turned(-delta.RotX, -delta.RotY, -delta.RotZ, delta.RotW, {-delta.TX, -delta.TY, -delta.TZ});
    at = {at.X / delta.SX * world.SX, at.Y / delta.SY * world.SY, at.Z / delta.SZ * world.SZ};
    z = world.TZ + Turned(world.RotX, world.RotY, world.RotZ, world.RotW, at).Z;
    return std::isfinite(z);
}

bool ReadMeshBoundsTop(void* skeletalMesh, float& top) {
    static void* s_fn = nullptr;
    if (!s_fn) {
        if (void* cls = R::FindClass(L"SkeletalMesh")) s_fn = R::FindFunction(cls, L"GetImportedBounds");
    }
    if (!skeletalMesh || !s_fn) return false;
    ParamFrame f(s_fn);
    if (!Call(skeletalMesh, f)) return false;
    struct { FVector origin, extent; float radius; } bounds{};   // FBoxSphereBounds
    static_assert(sizeof(bounds) == 28);
    if (!f.GetRaw(L"ReturnValue", &bounds, sizeof(bounds))) return false;
    top = bounds.origin.Z + bounds.extent.Z;
    return std::isfinite(top);
}

bool GetBoneWorldRotationByName(void* skelMeshComp, const wchar_t* boneName, FRotator& outRot) {
    if (!skelMeshComp || !boneName || !ResolveBoneFns()) return false;
    // SceneComponent::GetSocketRotation (a bone name is a valid socket name) -- resolved
    // lazily here so the location-only readers stay unaffected.
    static void* g_socketRotFn = nullptr;
    if (!g_socketRotFn) {
        if (void* sc = R::FindClass(P::name::SceneComponentClass))
            g_socketRotFn = R::FindFunction(sc, L"GetSocketRotation");
    }
    if (!g_socketRotFn) return false;
    int32_t n = 0;
    { ParamFrame f(g_numBonesFn); if (Call(skelMeshComp, f)) n = f.Get<int32_t>(L"ReturnValue"); }
    if (n <= 0) return false;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t name[8] = {};
        { ParamFrame nf(g_boneNameFn); nf.Set<int32_t>(L"BoneIndex", i);
          if (!Call(skelMeshComp, nf)) continue;
          nf.GetRaw(L"ReturnValue", name, sizeof(name)); }
        const std::wstring s = R::ToString(*reinterpret_cast<const R::FName*>(name));
        if (s == boneName) {
            ParamFrame rf(g_socketRotFn);
            rf.SetRaw(L"InSocketName", name, sizeof(name));
            if (!Call(skelMeshComp, rf)) return false;
            outRot = rf.Get<FRotator>(L"ReturnValue");
            return true;
        }
    }
    return false;
}

}  // namespace ue_wrap::engine
