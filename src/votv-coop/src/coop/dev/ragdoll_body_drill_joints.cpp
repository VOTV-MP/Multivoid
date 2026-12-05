// coop/dev/ragdoll_body_drill_joints.cpp -- the ragdoll drill's measure of each joint's stretch (see coop/dev/ragdoll_body_drill.h).
// The body runs on the prepared physics asset's 16 constraints with the linear motion locked, so the two bones of a joint should keep
// the distance they had at the rise. This file records that distance (the bind) at the rise, samples it on every tick of the fall,
// and says at the body verdict which joints stretched and whether the follow's pelvis write was running at that tick. It also says
// once the asset's projection settings and the bodies' solver iteration counts. Reported only: no check here decides anything, the
// rig run sets the bound.
//
// The bind is read on the drill's first shown tick, which follows the product's rise (simulate on) by at most a frame or two: a joint
// that stretched in that gap shows a bind that is already long, and the sample's "max" is then measured against it.

#include "ragdoll_body_drill_detail.h"

#include "coop/player/peer_ragdoll_asset.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_physics_asset.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <wchar.h>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace PA = ue_wrap::engine::physics_asset;
using ue_wrap::FVector;

constexpr float kReportOverCm = 3.f;
constexpr uint64_t kWriteWithinMs = 50;
constexpr int kBindPerLine = 4;

struct Bone {
    std::wstring name;
    ue_wrap::reflection::FName fname{};
    FVector at{};
    bool ok = false;  // the position read on the tick in hand
};

struct Joint {
    std::wstring child, parent;
    int a = -1, b = -1;  // indices into g_bones
    float bind = 0.f, max = 0.f, last = 0.f;
    uint64_t maxAfterMs = 0;
    bool maxWriting = false;
    bool tracked = false;
};

std::vector<Bone> g_bones;
std::vector<Joint> g_joints;
bool g_bound = false, g_reported = false;
uint64_t g_riseMs = 0, g_samples = 0, g_lastSampleMs = 0;

int BoneIndex(const std::wstring& name) {
    for (size_t i = 0; i < g_bones.size(); ++i)
        if (::_wcsicmp(g_bones[i].name.c_str(), name.c_str()) == 0) return static_cast<int>(i);
    Bone b;
    b.name = name;
    if (!E::InternBoneName(name.c_str(), b.fname)) return -1;
    g_bones.push_back(b);
    return static_cast<int>(g_bones.size()) - 1;
}

// Every bone's world position, once per tick (a joint's two bones share the read). False when no bone read.
bool ReadBones(void* mesh) {
    bool any = false;
    for (Bone& b : g_bones) {
        b.ok = E::GetBoneWorldLocation(mesh, b.fname, b.at);
        any = any || b.ok;
    }
    return any;
}

float Dist(const FVector& p, const FVector& q) {
    const float dx = p.X - q.X, dy = p.Y - q.Y, dz = p.Z - q.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool FollowWriting(uint64_t now, uint64_t lastWriteMs) { return lastWriteMs != 0 && now >= lastWriteMs && now - lastWriteMs <= kWriteWithinMs; }

}  // namespace

void JointsReset() {
    g_bones.clear();
    g_joints.clear();
    g_bound = g_reported = false;
    g_riseMs = g_samples = g_lastSampleMs = 0;
}

void JointsBind(void* mesh, uint64_t now) {
    JointsReset();
    void* const asset = coop::peer_ragdoll_asset::Prepared();
    const int n = asset ? PA::ConstraintCount(asset) : -1;
    if (!mesh || n <= 0) {
        Fact("joint stretch: not tracked, the physics asset's constraints could not be listed");
        return;
    }
    g_riseMs = now;
    for (int i = 0; i < n; ++i) {
        PA::ConstraintInfo c;
        if (!PA::ReadConstraint(asset, i, c)) continue;
        Joint j;
        j.child = c.child;
        j.parent = c.parent;
        j.a = BoneIndex(c.child);
        j.b = BoneIndex(c.parent);
        g_joints.push_back(j);
    }
    ReadBones(mesh);
    int tracked = 0;
    std::string line;
    int inLine = 0;
    for (Joint& j : g_joints) {
        // A bone with no simulating body cannot stretch a joint; a joint on one is named and left out.
        bool simA = false, simB = false;
        const bool bodies = j.a >= 0 && j.b >= 0 && E::ReadBodySimulating(mesh, g_bones[static_cast<size_t>(j.a)].name.c_str(), simA) &&
                            E::ReadBodySimulating(mesh, g_bones[static_cast<size_t>(j.b)].name.c_str(), simB);
        if (!bodies || !simA || !simB || !g_bones[static_cast<size_t>(j.a)].ok || !g_bones[static_cast<size_t>(j.b)].ok) {
            Fact("joint stretch: %ls-%ls not tracked (a bone did not read or has no simulating body)", j.child.c_str(), j.parent.c_str());
            continue;
        }
        j.bind = Dist(g_bones[static_cast<size_t>(j.a)].at, g_bones[static_cast<size_t>(j.b)].at);
        j.tracked = true;
        ++tracked;
        char one[96];
        std::snprintf(one, sizeof(one), " %ls-%ls %.1f;", j.child.c_str(), j.parent.c_str(), static_cast<double>(j.bind));
        line += one;
        if (++inLine == kBindPerLine) {
            Fact("joint stretch bind (cm):%s", line.c_str());
            line.clear();
            inLine = 0;
        }
    }
    if (inLine != 0) Fact("joint stretch bind (cm):%s", line.c_str());
    Fact("joint stretch: %d of %d joints tracked from the rise", tracked, static_cast<int>(g_joints.size()));
    g_bound = tracked > 0;
}

void JointsSample(void* mesh, uint64_t now, uint64_t followLastWriteMs) {
    if (!g_bound || !mesh || !ReadBones(mesh)) return;
    ++g_samples;
    g_lastSampleMs = now;
    for (Joint& j : g_joints) {
        if (!j.tracked) continue;
        const Bone& a = g_bones[static_cast<size_t>(j.a)];
        const Bone& b = g_bones[static_cast<size_t>(j.b)];
        if (!a.ok || !b.ok) continue;
        const float stretch = std::fabs(Dist(a.at, b.at) - j.bind);
        j.last = stretch;
        if (stretch > j.max) {
            j.max = stretch;
            j.maxAfterMs = now >= g_riseMs ? now - g_riseMs : 0;
            j.maxWriting = FollowWriting(now, followLastWriteMs);
        }
    }
}

void JointsReport() {
    if (g_reported) return;
    if (!g_bound) {
        Fact("joint stretch: nothing to report, no joint was tracked from the rise");
        return;
    }
    g_reported = true;
    const Joint* worst = nullptr;
    int over = 0, tracked = 0;
    for (const Joint& j : g_joints) {
        if (!j.tracked) continue;
        ++tracked;
        if (!worst || j.max > worst->max) worst = &j;
        if (j.max <= kReportOverCm) continue;
        ++over;
        Fact("joint stretch: %ls-%ls bind %.1f cm, max %.1f cm (at %llu ms after the rise), at the end %.1f cm, follow writing then=%d",
             j.child.c_str(), j.parent.c_str(), static_cast<double>(j.bind), static_cast<double>(j.max),
             static_cast<unsigned long long>(j.maxAfterMs), static_cast<double>(j.last), j.maxWriting ? 1 : 0);
    }
    Fact("joint stretch summary: worst %ls-%ls max %.1f cm (at %llu ms after the rise), follow writing then=%d (a write within %llu ms); "
         "%d of %d joints over %.0f cm; %llu samples over %llu ms (reported, not judged)",
         worst->child.c_str(), worst->parent.c_str(), static_cast<double>(worst->max), static_cast<unsigned long long>(worst->maxAfterMs),
         worst->maxWriting ? 1 : 0, static_cast<unsigned long long>(kWriteWithinMs), over, tracked, static_cast<double>(kReportOverCm),
         static_cast<unsigned long long>(g_samples),
         static_cast<unsigned long long>(g_lastSampleMs >= g_riseMs ? g_lastSampleMs - g_riseMs : 0));
}

void SayAssetSettings() {
    static bool said = false;
    void* const asset = coop::peer_ragdoll_asset::Prepared();
    if (said || !asset) return;
    said = true;
    const int n = PA::ConstraintCount(asset);
    for (int i = 0; i < n; ++i) {
        PA::ConstraintInfo c;
        PA::ProjectionSettings p;
        if (!PA::ReadConstraint(asset, i, c)) continue;
        if (!PA::ReadProjection(asset, i, p)) {
            Fact("asset joint #%d %ls-%ls: the projection settings did not read (unread)", i, c.child.c_str(), c.parent.c_str());
            continue;
        }
        Fact("asset joint #%d %ls-%ls: bEnableProjection %d, soft projection %d, linear tolerance %.2f cm, angular tolerance %.2f deg, "
             "alpha linear %.2f angular %.2f (-1: not reflected)", i, c.child.c_str(), c.parent.c_str(), p.enabled, p.softEnabled,
             static_cast<double>(p.linearTolerance), static_cast<double>(p.angularTolerance), static_cast<double>(p.linearAlpha),
             static_cast<double>(p.angularAlpha));
    }
    PA::BodySolverIterations it;
    if (PA::ReadBodySolverIterations(asset, it))
        Fact("asset bodies: %d bodies, PositionSolverIterationCount %d..%d, VelocitySolverIterationCount %d..%d (the setups' DefaultInstance)",
             it.bodies, it.positionMin, it.positionMax, it.velocityMin, it.velocityMax);
    else
        Fact("asset bodies: the solver iteration counts did not read (unread)");
}

}  // namespace coop::dev::ragdoll_body_drill::detail
