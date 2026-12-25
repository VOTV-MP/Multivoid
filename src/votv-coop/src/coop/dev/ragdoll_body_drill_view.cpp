// coop/dev/ragdoll_body_drill_view.cpp -- the viewer's judge of one fall (see coop/dev/ragdoll_body_drill.h): each check is decided at
// its own event and the first failure ends the arm. The events are the puppet display's own: the rise (its first shown tick), the
// settle (a rounds arm: 3 s after the follow's rest latch closed; the body is judged there), the end (the tick after the display went
// away, judged on the last sample taken before it, since the end's restore moves the Mesh in the same frame; it judges the body of an
// arm that has no settle) and the recover (the first fresh pose of the sender after the end). The reads are the product's accessors
// (RemotePlayer::IsRagdollDisplayed, FlopComponent, OwnFallenMesh, PlushActor, LastStreamed) and engine reads on the Mesh; the
// measures are ported from the probe's follow and measure code.

#include "ragdoll_body_drill_detail.h"

#include "coop/player/peer_ragdoll_asset.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics_asset.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace Pup = ue_wrap::puppet;
using ue_wrap::FVector;
using PeerRagdollStreamed = coop::PeerRagdoll::Streamed;

enum class Phase { Off, WaitRise, Falling, WaitRecover };

constexpr uint64_t kRiseBoundMs = 60000, kRiseWaitMs = 2500, kRecoverBoundMs = 5000, kLyingAtArmMs = 2000;
constexpr float kDropMinCm = 25.f, kBendMinDeg = 20.f, kRecoverCm = 5.f, kPlushRiseCm = 30.f;
constexpr float kRestCms = 5.f;
constexpr uint64_t kEnoughRestMs = 1500, kLimbPeriodMs = 100;
// The rest judge. The window opens when the PRODUCT's rest latch closes (the follow's own `atRest`: the sender's streamed pelvis
// under its rest speed for its rest time, 500 ms by default), never at the drill's own reading of the sender's speed: before
// the latch closes the follow is still approaching, and its writes alternate with skips at the dead band's edge, which is no
// resting body being pushed. The SETTLED event is kRestWindowMs after that, with no break of the latch. Over that window the follow
// is judged by its own writes, the cause of the defect a viewer
// saw (the follow kept writing velocity into a resting body): the runs of writes that began after it had slept (WAKES, one is
// legitimate: the error passed the wake distance) and the time the writes drove the body. FAIL when the wakes pass kWakesMax or
// the written time passes kWriteMaxMs. The body's own speed is REPORTED and never judged: measured, a body settling naturally
// re-moves at 16-31 cm/s and one topple read 263 cm/s, while a spring kicking the sleeping body read only 20-48 cm/s at the
// pelvis, so the two overlap and the speed cannot tell physics from a defect. A JERK of the report is the body's pelvis speed
// crossing UP through kJerkCms after it was under kJerkLowCms (hysteresis 10/15). No settled event within kSettleBoundMs of the
// rise is INVALID: the follow's rest latch never stayed closed for kRestWindowMs.
constexpr float kJerkCms = 15.f, kJerkLowCms = 10.f;
constexpr int kJerkPeaks = 4, kWakesMax = 1;
constexpr uint64_t kRestWindowMs = 3000, kSettleBoundMs = 10000, kWriteMaxMs = 1500;
// The skin leg: the body must still have kSkinRoomMinCm to fall when the swap lands (else the leg proved nothing: INVALID), and then
// fall kSkinAfterMinCm of it.
constexpr float kSkinRoomMinCm = 40.f, kSkinAfterMinCm = 20.f;
constexpr int kBones = 10, kLimbs = 4, kRing = 1024;

// The bones the measures read: the trunk, then four limbs as a first and a second bone.
const wchar_t* const kBoneName[kBones] = {L"pelvis",     L"chest",    L"thigh_L",   L"lowerLeg_L", L"thigh_R",
                                          L"lowerLeg_R", L"upperarm_L", L"forearm_L", L"upperarm_R", L"forearm_R"};

Phase g_phase = Phase::Off;
ViewSpec g_s;
bool g_ev[4] = {};
uint64_t g_armMs = 0, g_activeMs = 0, g_endMs = 0, g_limbMs = 0, g_restSince = 0, g_risenMs = 0;
// The rest window: from the closing of the follow's rest latch (g_latchSince) the follow's counters are kept, and kRestWindowMs
// later the growth is the judge's input. The body's speed over it is reported. g_restSince is the sender's own speed reading,
// which a plush display (it has no follow) settles on.
uint64_t g_latchSince = 0;   // when the follow's rest latch was first read closed in this streak (0: open)
bool g_restDone = false;     // the latch stayed closed for kRestWindowMs: the window below is complete
int g_restWakes0 = 0, g_restWakes = 0;                  // the follow's wakes when the latch closed, and over the window
uint64_t g_restWrite0 = 0, g_restWriteMs = 0;           // the follow's written time when the latch closed, and over the window
int g_jerks = 0;             // reported: the jerks of the window (a pelvis speed crossing up through kJerkCms)
bool g_armed = false;        // the speed was under kJerkLowCms since the last jerk (or at some point of the window): a crossing counts
bool g_jerkOpen = false;     // inside a jerk: from its crossing until the speed is under kJerkLowCms again
float g_jerkPeak[kJerkPeaks] = {};  // the peaks of the first jerks, cm/s
float g_restMax = 0.f;       // the body's largest pelvis speed in the window, cm/s
uint32_t g_posesAtEnd = 0;
int g_recoverTicks = 0;
bool g_haveSnap = false, g_enoughSaid = false, g_haveLast = false, g_judged = false;
FVector g_snapLoc{}, g_lastPelvis{};
std::string g_skinAtArm;  // the skin the puppet wore when the fall was armed
bool g_skinSeen = false;  // the puppet's applied skin changed while the body was shown
float g_skinZ = 0.f;      // the body's pelvis height when that was read
bool g_skinBodiesPending = false;  // a skin change was read last tick: the bodies' simulate state is read on this one
float g_riseZ = 0.f, g_standAngle[kLimbs] = {}, g_maxBend[kLimbs] = {};
PeerRagdollStreamed g_lastStreamed;
void* g_plush = nullptr;
struct Sample {
    uint64_t atMs;
    float cms;
    bool jerk;  // the sample that crossed up through kJerkCms
};
Sample g_ring[kRing];
int g_ringHead = 0, g_ringN = 0;  // the body's pelvis speeds in the rest window, for the verdict's log
int g_motionJudged = 0, g_restJudged = 0;  // the rises of the arm whose motion was judged, and those among them whose rest window was reached

float Len3(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }
FVector Sub(const FVector& a, const FVector& b) { return FVector{a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }
float Dist3(const FVector& a, const FVector& b) { return Len3(Sub(a, b)); }
float Xy(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

float AngleDeg(const FVector& a, const FVector& b) {
    const float la = Len3(a), lb = Len3(b);
    if (la < 1e-3f || lb < 1e-3f) return 0.f;
    float c = (a.X * b.X + a.Y * b.Y + a.Z * b.Z) / (la * lb);
    c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
    return std::acos(c) * 57.29578f;
}

coop::RemotePlayer& Puppet() { return coop::puppet_drive::Puppet(g_s.slot); }

bool ReadBones(void* mesh, FVector (&out)[kBones]) {
    for (int i = 0; i < kBones; ++i)
        if (!E::GetBoneWorldLocationByName(mesh, kBoneName[i], out[i])) return false;
    return true;
}

// Limb i's first-to-second bone direction against the trunk (pelvis to chest).
float LimbAngle(const FVector (&p)[kBones], int i) {
    return AngleDeg(Sub(p[3 + 2 * i], p[2 + 2 * i]), Sub(p[1], p[0]));
}

void Raise(ViewEvent e) { g_ev[static_cast<int>(e)] = true; }

// ---- the rise ---------------------------------------------------------------------------------------------------------------

// The style, and what each shows at its first shown tick. False after a Fail.
bool DecideRise() {
    coop::RemotePlayer& p = Puppet();
    const PeerRagdollStreamed st = p.LastStreamed();
    void* const mesh = p.OwnFallenMesh();
    void* const plush = p.PlushActor();
    void* const own = Pup::GetNativeBodyMeshComponent(p.actor());
    if (!st.have) {
        Fail("rise: the fall is shown and no streamed pelvis was recorded");
        return false;
    }
    if (g_s.plush) {
        FVector at{};
        if (!plush || mesh) {
            Fail("rise: the plush display was expected and the fall is shown as %s", mesh ? "a body" : "nothing");
            return false;
        }
        if (!E::TryGetActorLocation(plush, at) || Dist3(at, st.pelvis) > kPlushRiseCm) {
            Fail("rise: the plush is %.0f cm from the streamed pelvis (max %.0f)", static_cast<double>(Dist3(at, st.pelvis)),
                 static_cast<double>(kPlushRiseCm));
            return false;
        }
        if (!own || !E::GetComponentAttachParent(own)) {
            Fail("rise: the puppet's Mesh is detached under the plush display");
            return false;
        }
        g_plush = plush;
        Fact("rise ok (plush): the plush stands %.0f cm from the streamed pelvis, the Mesh is attached",
             static_cast<double>(Dist3(at, st.pelvis)));
        return true;
    }
    if (!mesh || plush) {
        Fail("rise: the body display was expected and the fall is shown as %s", plush ? "the plush" : "nothing");
        return false;
    }
    void* const child = Pup::GetMeshPlayerVisibleComponent(p.actor());
    if (!E::IsComponentVisible(mesh)) {
        Fail("rise: the Mesh is not visible");
        return false;
    }
    if (E::GetComponentAttachParent(mesh)) {
        Fail("rise: the Mesh is still attached to its parent");
        return false;
    }
    if (!child || E::IsComponentVisible(child)) {
        Fail("rise: the child mesh is %s", child ? "still visible" : "missing");
        return false;
    }
    FVector bones[kBones];
    if (!ReadBones(mesh, bones)) {
        Fail("rise: the Mesh's bones did not read");
        return false;
    }
    g_riseZ = bones[0].Z;
    for (int i = 0; i < kLimbs; ++i) {
        g_standAngle[i] = LimbAngle(bones, i);
        g_maxBend[i] = 0.f;
    }
    g_lastPelvis = bones[0];
    g_haveLast = true;
    JointsBind(mesh, NowMs());
    // The place is the number the product read right after its placement, XY only (Z is falling): this tick may come many
    // frames after the rise, by when the follow's pull and the depenetration have moved the pelvis, so a pelvis that was never
    // placed would read as placed.
    const coop::PeerRagdoll::RisePlacement placed = p.RisePlaced();
    const float placedXy = placed.xyCm;
    if (g_s.riseMaxCm >= 0.f && (placedXy < 0.f || placedXy > g_s.riseMaxCm)) {
        Fail("rise: the Mesh's pelvis lay %.0f cm from the streamed pelvis in XY right after the placement (max %.0f): it was not "
             "placed over it", static_cast<double>(placedXy), static_cast<double>(g_s.riseMaxCm));
        return false;
    }
    // The height is the same read: the body starts in the air only by the late join's feet rule, never on a live rise.
    const float above = placed.aboveCm;
    if (g_s.riseAboveMaxCm >= 0.f && above <= coop::PeerRagdoll::kHeightUnread) {
        Fail("rise: the body's height above the streamed pelvis was not read");
        return false;
    }
    if (g_s.riseAboveMaxCm >= 0.f && above > g_s.riseAboveMaxCm) {
        Fail("rise: the body started %.0f cm above the streamed pelvis (max %.0f)", static_cast<double>(above),
             static_cast<double>(g_s.riseAboveMaxCm));
        return false;
    }
    Fact("rise ok (body): Mesh visible and detached, child hidden, no plush; pelvis %.0f cm from the streamed pelvis in XY right "
         "after the placement and %.0f cm above it, %.0f cm in 3D at this tick, at Z %.0f", static_cast<double>(placedXy),
         static_cast<double>(above), static_cast<double>(Dist3(bones[0], st.pelvis)), static_cast<double>(g_riseZ));
    return true;
}

// ---- the fall ---------------------------------------------------------------------------------------------------------------

bool JudgeBody(uint64_t now);

// One tick after a skin change reached the body: every physics body of the Mesh must still simulate. The bodies are the physics
// asset's own (every bone a constraint names, the joint's child and parent), read through IsSimulatingPhysics per bone. The fall
// check cannot say this alone: the follow's pull also lowers a pelvis whose bodies stopped. False after a verdict.
bool CheckSkinBodies(void* mesh) {
    void* const asset = coop::peer_ragdoll_asset::Prepared();
    const int joints = asset ? ue_wrap::engine::physics_asset::ConstraintCount(asset) : -1;
    std::vector<std::wstring> bodies;
    for (int i = 0; i < joints; ++i) {
        ue_wrap::engine::physics_asset::ConstraintInfo c;
        if (!ue_wrap::engine::physics_asset::ReadConstraint(asset, i, c)) continue;
        for (const std::wstring* bone : {&c.child, &c.parent}) {
            bool known = false;
            for (const std::wstring& b : bodies) known = known || b == *bone;
            if (!known) bodies.push_back(*bone);
        }
    }
    if (bodies.empty()) {
        Invalid("skin: the physics asset's bodies could not be listed to read whether they simulate");
        return false;
    }
    size_t stopped = 0;
    for (const std::wstring& bone : bodies) {
        bool simulating = false;
        if (!E::ReadBodySimulating(mesh, bone.c_str(), simulating)) {
            Invalid("skin: IsSimulatingPhysics did not run on the Mesh");
            return false;
        }
        if (!simulating) ++stopped;
    }
    if (stopped != 0) {
        Fail("skin: %llu of %llu bodies stopped simulating after the skin change", static_cast<unsigned long long>(stopped),
             static_cast<unsigned long long>(bodies.size()));
        return false;
    }
    Fact("skin bodies ok: all %llu physics bodies of the Mesh still simulate one tick after the skin change",
         static_cast<unsigned long long>(bodies.size()));
    return true;
}

// The report of the window restarts with the rest.
void ClearRest() {
    g_jerks = 0;
    g_armed = g_jerkOpen = false;
    for (float& p : g_jerkPeak) p = 0.f;
    g_restMax = 0.f;
    g_ringHead = g_ringN = 0;
}

// One tick of the body's pelvis speed in the window. Reported only.
bool NoteJerk(float cms) {
    if (cms < kJerkLowCms) {
        g_armed = true;
        g_jerkOpen = false;
        return false;
    }
    bool started = false;
    if (g_armed && cms > kJerkCms) {
        g_armed = false;
        g_jerkOpen = true;
        ++g_jerks;
        started = true;
    }
    if (g_jerkOpen && g_jerks <= kJerkPeaks && cms > g_jerkPeak[g_jerks - 1]) g_jerkPeak[g_jerks - 1] = cms;
    return started;
}

// The peaks of the jerks so far, "a, b" (the first kJerkPeaks of them).
std::string JerkPeaksText() {
    std::string out;
    for (int i = 0; i < g_jerks && i < kJerkPeaks; ++i) {
        char one[24];
        std::snprintf(one, sizeof(one), "%s%.0f", i ? ", " : "", static_cast<double>(g_jerkPeak[i]));
        out += one;
    }
    return out;
}

// One tick of the rest window, while the follow's rest latch is closed: the body's pelvis speed `cms` goes to the report
// (`velRead` false: not read this tick), and once kRestWindowMs have passed the follow's growth over the window is kept for the judge.
void TrackRest(const PeerRagdollStreamed& st, bool velRead, float cms, uint64_t now) {
    if (g_restDone || g_latchSince == 0) return;
    if (velRead) {
        if (cms > g_restMax) g_restMax = cms;
        const bool jerk = NoteJerk(cms);
        g_ring[g_ringHead] = Sample{now, cms, jerk};
        g_ringHead = (g_ringHead + 1) % kRing;
        if (g_ringN < kRing) ++g_ringN;
    }
    if (now - g_latchSince < kRestWindowMs) return;
    g_restDone = true;
    g_restWakes = st.wakes - g_restWakes0;
    g_restWriteMs = st.writeMs - g_restWrite0;
}

// One tick of the fall. The settled event judges a settle arm's body (JudgeBody) and raises Enough; after a Fail nothing is raised.
void SampleFall(void* mesh, uint64_t now) {
    const PeerRagdollStreamed st = Puppet().LastStreamed();
    g_lastStreamed = st;
    if (st.have) {
        if (Len3(st.linVel) < kRestCms) {
            if (g_restSince == 0) g_restSince = now;
        } else {
            g_restSince = 0;
        }
        if (st.atRest) {
            if (g_latchSince == 0) {
                g_latchSince = now;
                g_restWakes0 = st.wakes;
                g_restWrite0 = st.writeMs;
                if (!g_restDone)
                    Fact("rest window opens: the follow's rest latch closed, %d wakes and %llu ms written so far, the streamed speed "
                         "%.0f cm/s", st.wakes, static_cast<unsigned long long>(st.writeMs), static_cast<double>(Len3(st.linVel)));
            }
        } else {
            g_latchSince = 0;
            if (!g_restDone) ClearRest();
        }
    }
    if (mesh) {
        if (g_skinBodiesPending) {
            g_skinBodiesPending = false;
            if (!CheckSkinBodies(mesh)) return;
        }
        FVector pelvis{};
        if (E::GetBoneWorldLocationByName(mesh, kBoneName[0], pelvis)) {
            g_lastPelvis = pelvis;
            g_haveLast = true;
            if (!g_skinSeen && Puppet().AppliedSkin() != g_skinAtArm) {
                g_skinSeen = true;
                g_skinZ = pelvis.Z;
                g_skinBodiesPending = g_s.skinMidFall;
                Fact("a skin change reached the body mid-fall: its pelvis Z %.0f, the streamed pelvis Z %.0f", static_cast<double>(pelvis.Z),
                     static_cast<double>(st.have ? st.pelvis.Z : 0.f));
            }
        }
        JointsSample(mesh, now, st.lastWriteMs);
        FVector v{};
        const bool velRead = E::ReadBodyLinearVelocity(mesh, kBoneName[0], v);
        TrackRest(st, velRead, velRead ? Len3(v) : 0.f, now);
        if (now - g_limbMs >= kLimbPeriodMs) {
            g_limbMs = now;
            FVector bones[kBones];
            if (ReadBones(mesh, bones))
                for (int i = 0; i < kLimbs; ++i) {
                    const float change = LimbAngle(bones, i) - g_standAngle[i];
                    if (std::fabs(change) > std::fabs(g_maxBend[i])) g_maxBend[i] = change;
                }
        }
    }
    // The settled event is the rest window's end; a plush display has no follow, so it settles on the sender's rest.
    const bool plushOver = !mesh && g_restSince != 0 && now - g_restSince >= kEnoughRestMs;
    if (!g_enoughSaid && (g_restDone || plushOver)) {
        g_enoughSaid = true;
        if (g_s.settle && mesh && !JudgeBody(now)) return;
        Raise(ViewEvent::Enough);
    }
}

// ---- the end ----------------------------------------------------------------------------------------------------------------

// A measure, not a check: the heights of the body's last pelvis and the streamed one, and what a line straight down from the
// body's pelvis hits first (statics, dynamics, pawns, physics bodies; the puppet itself ignored), so a body that rests above the
// sender's plush says what it rests on.
void SayWhatItLayOn(coop::RemotePlayer& p, const PeerRagdollStreamed& st) {
    constexpr float kDownCm = 600.f;
    constexpr uint8_t kTypes[] = {0, 1, 2, 3};
    void* const self = p.actor();
    ue_wrap::trace::Hit hit;
    void* const ignore[] = {self};
    const bool traced = self && ue_wrap::trace::LineHitForObjects(self, g_lastPelvis, FVector{g_lastPelvis.X, g_lastPelvis.Y, g_lastPelvis.Z - kDownCm},
                                                                  kTypes, 4, ignore, 1, &hit);
    if (!traced) {
        Fact("end: the body's pelvis Z %.0f, the streamed pelvis Z %.0f; the line down from the body's pelvis could not be traced",
             static_cast<double>(g_lastPelvis.Z), static_cast<double>(st.pelvis.Z));
    } else if (!hit.blocked) {
        Fact("end: the body's pelvis Z %.0f, the streamed pelvis Z %.0f; the line %.0f cm down from the body's pelvis hit nothing",
             static_cast<double>(g_lastPelvis.Z), static_cast<double>(st.pelvis.Z), static_cast<double>(kDownCm));
    } else {
        Fact("end: the body's pelvis Z %.0f, the streamed pelvis Z %.0f; the line down from the body's pelvis hits %ls (component %ls) "
             "%.0f cm below it, at Z %.0f", static_cast<double>(g_lastPelvis.Z), static_cast<double>(st.pelvis.Z),
             ue_wrap::reflection::ClassNameOf(hit.actor).c_str(), ue_wrap::reflection::ClassNameOf(hit.component).c_str(),
             static_cast<double>(g_lastPelvis.Z - hit.point.Z), static_cast<double>(hit.point.Z));
    }
}

// The report of the rest window, said at every body verdict: the body's pelvis speeds of the window (when, before the verdict, and
// the speed; a sample that crossed up through kJerkCms is marked with a star), the jerks and their peaks, the body's largest
// speed, and the time since the follow's last write and the sender's speed. Reported, never judged. The samples go in lines of
// kRingLine.
void SayRestRing(uint64_t now) {
    constexpr int kRingLine = 20;
    const PeerRagdollStreamed st = Puppet().LastStreamed();
    char since[48], jerks[96];
    if (st.lastWriteMs == 0) std::snprintf(since, sizeof(since), "never");
    else std::snprintf(since, sizeof(since), "%lld ms ago", static_cast<long long>(now) - static_cast<long long>(st.lastWriteMs));
    if (g_jerks == 0) std::snprintf(jerks, sizeof(jerks), "none");
    else std::snprintf(jerks, sizeof(jerks), "%d (peaks %s cm/s)", g_jerks, JerkPeaksText().c_str());
    Fact("rest ring (reported): %d samples of the rest window, %lld ms since the follow's rest latch closed; jerks %s; the body's "
         "largest %.0f cm/s; the follow's last write %s; the sender's speed %.0f cm/s", g_ringN,
         g_latchSince == 0 ? 0LL : static_cast<long long>(now) - static_cast<long long>(g_latchSince), jerks,
         static_cast<double>(g_restMax), since, static_cast<double>(Len3(st.linVel)));
    std::string line;
    int inLine = 0;
    for (int k = 0; k < g_ringN; ++k) {
        // The ring is a circle: its oldest sample sits at g_ringHead once it is full.
        const Sample& s = g_ring[(g_ringN < kRing ? k : (g_ringHead + k) % kRing)];
        char one[32];
        std::snprintf(one, sizeof(one), " -%llu:%.0f%s", static_cast<unsigned long long>(now - s.atMs), static_cast<double>(s.cms),
                      s.jerk ? "*" : "");
        line += one;
        if (++inLine == kRingLine) {
            Fact("rest ring samples (reported; ms before the verdict : cm/s):%s", line.c_str());
            line.clear();
            inLine = 0;
        }
    }
    if (inLine != 0) Fact("rest ring samples (reported; ms before the verdict : cm/s):%s", line.c_str());
}

// The body's judgement: its fall, its limbs, where it lies and its rest window, on the samples taken up to `now`. A settle arm
// calls it at the settled event; any other arm, and a settle arm whose fall ended before it settled, at the end.
bool JudgeBody(uint64_t now) {
    coop::RemotePlayer& p = Puppet();
    const PeerRagdollStreamed& st = g_lastStreamed;
    if (!g_haveLast || !st.have) {
        Fail("end: the body's pelvis or the streamed pelvis was never read");
        return false;
    }
    SayWhatItLayOn(p, st);
    JointsReport();
    if (p.OwnFallenMesh() && !JudgeOutfit(p.actor(), p.AppliedSkin(), "fallen")) return false;
    if (g_s.skinMidFall) {
        // An engine guard, with no product code behind it: the swap rebuilds the body's physics bodies and the engine itself keeps
        // them simulating (measured), so the body must still fall. If a game update changes SetSkeletalMesh, this leg catches it.
        // How far it still had to fall then is read against the sender's plush, where it ends.
        const float room = g_skinZ - st.pelvis.Z, after = g_skinZ - g_lastPelvis.Z;
        if (!g_skinSeen) {
            Invalid("skin: no skin change reached the body during the fall (the sender asks after the rise)");
            return false;
        }
        if (room < kSkinRoomMinCm) {
            Invalid("skin: the skin change landed with the body only %.0f cm above the sender's plush (needs %.0f): too late to prove "
                    "the bodies keep simulating", static_cast<double>(room), static_cast<double>(kSkinRoomMinCm));
            return false;
        }
        if (after < kSkinAfterMinCm) {
            Fail("skin: the body fell only %.0f cm after the skin change, with %.0f cm to fall (needs %.0f): its physics bodies "
                 "stopped simulating", static_cast<double>(after), static_cast<double>(room), static_cast<double>(kSkinAfterMinCm));
            return false;
        }
        Fact("skin ok: the swap landed with %.0f cm to fall and the body fell %.0f cm after it", static_cast<double>(room),
             static_cast<double>(after));
    }
    const float drop = g_riseZ - g_lastPelvis.Z;
    if (g_s.judgeMotion && drop < kDropMinCm) {
        Fail("end: the body's pelvis fell only %.0f cm from its rise height (needs %.0f): it did not simulate",
             static_cast<double>(drop), static_cast<double>(kDropMinCm));
        return false;
    }
    int bent = 0;
    for (int i = 0; i < kLimbs; ++i)
        if (std::fabs(g_maxBend[i]) > kBendMinDeg) ++bent;
    if (g_s.judgeMotion && bent < 2) {
        Fail("end: %d of 4 limbs bent over %.0f degrees (needs 2)", bent, static_cast<double>(kBendMinDeg));
        return false;
    }
    const float apart = Xy(g_lastPelvis, st.pelvis);
    if (apart > g_s.endMaxCm) {
        Fail("end: the body's pelvis is %.0f cm from the sender's streamed pelvis in XY (max %.0f)", static_cast<double>(apart),
             static_cast<double>(g_s.endMaxCm));
        return false;
    }
    // The rest window is complete only when the follow's rest latch stayed closed for kRestWindowMs before this verdict.
    const bool rested = g_restDone;
    SayRestRing(now);
    if (g_s.judgeMotion && rested && g_restWakes > kWakesMax) {
        // The run ends here, before the fall does: the follow's end line would never print.
        p.SayRagdollFollowEnd();
        Fail("end: the follow woke %d times in %llu s after its rest latch closed (at most %d): it keeps pushing a resting body",
             g_restWakes, static_cast<unsigned long long>(kRestWindowMs / 1000), kWakesMax);
        return false;
    }
    if (g_s.judgeMotion && rested && g_restWriteMs > kWriteMaxMs) {
        p.SayRagdollFollowEnd();
        Fail("end: the follow wrote for %llu ms of the %llu s after its rest latch closed (at most %llu): it never rests",
             static_cast<unsigned long long>(g_restWriteMs), static_cast<unsigned long long>(kRestWindowMs / 1000),
             static_cast<unsigned long long>(kWriteMaxMs));
        return false;
    }
    // "judged" only where the arm judges motion: a join arm reads the window and decides nothing on it.
    Fact("end ok (body): pelvis fell %.0f cm, %d of 4 limbs bent over %.0f deg, %.0f cm from the streamed pelvis, rest %s", static_cast<double>(drop),
         bent, static_cast<double>(kBendMinDeg), static_cast<double>(apart),
         !rested ? "window unreached (not judged)" : (g_s.judgeMotion ? "judged" : "read, not judged"));
    if (rested)
        Fact("rest: the follow woke %d times (at most %d) and wrote %llu ms (at most %llu) of the %llu s after its rest latch closed; "
             "the body's speed in it (reported): largest %.0f cm/s, %d jerks", g_restWakes, kWakesMax,
             static_cast<unsigned long long>(g_restWriteMs), static_cast<unsigned long long>(kWriteMaxMs),
             static_cast<unsigned long long>(kRestWindowMs / 1000), static_cast<double>(g_restMax), g_jerks);
    if (g_s.judgeMotion) {
        ++g_motionJudged;
        if (rested) ++g_restJudged;
    }
    g_judged = true;
    return true;
}

bool DecideEnd(uint64_t now) {
    if (g_s.plush) {
        if (Puppet().PlushActor()) {
            Fail("end: the plush is still the shown display after the fall ended");
            return false;
        }
        Fact("end ok (plush): the plush display is gone (%s)", ue_wrap::reflection::IsLive(g_plush) ? "its actor not yet reaped" : "reaped");
        return true;
    }
    if (g_judged) {
        Fact("end ok (body): the display is gone; the fall was judged when it settled");
        return true;
    }
    return JudgeBody(now);
}

// ---- the recover ------------------------------------------------------------------------------------------------------------

bool DecideRecover() {
    coop::RemotePlayer& p = Puppet();
    void* const own = Pup::GetNativeBodyMeshComponent(p.actor());
    void* const child = Pup::GetMeshPlayerVisibleComponent(p.actor());
    if (!own || !E::IsComponentVisible(own) || !child || !E::IsComponentVisible(child)) {
        Fail("recover: the puppet's meshes are not shown again (Mesh %d, child %d)", own && E::IsComponentVisible(own) ? 1 : 0,
             child && E::IsComponentVisible(child) ? 1 : 0);
        return false;
    }
    if (!E::GetComponentAttachParent(own)) {
        Fail("recover: the Mesh is not attached again");
        return false;
    }
    FVector loc{};
    ue_wrap::FRotator rot{};
    if (g_haveSnap && !g_s.plush && E::GetComponentRelativeTransform(own, loc, rot) && Dist3(loc, g_snapLoc) > kRecoverCm) {
        Fail("recover: the Mesh lies %.0f cm from its saved relative transform (max %.0f)", static_cast<double>(Dist3(loc, g_snapLoc)),
             static_cast<double>(kRecoverCm));
        return false;
    }
    if (!JudgeOutfit(p.actor(), p.AppliedSkin(), "recover")) return false;
    Fact("recover ok: the Mesh is attached%s and both meshes are shown", g_haveSnap && !g_s.plush ? " at its saved transform" : "");
    return true;
}

}  // namespace

void ViewArm(const ViewSpec& spec) {
    g_s = spec;
    g_phase = Phase::WaitRise;
    g_armMs = NowMs();
    g_activeMs = g_endMs = g_limbMs = g_restSince = g_latchSince = g_risenMs = 0;
    ClearRest();
    g_restDone = false;
    g_enoughSaid = g_haveLast = g_haveSnap = g_judged = false;
    g_skinAtArm = Puppet().AppliedSkin();
    g_skinSeen = false;
    g_skinZ = 0.f;
    g_skinBodiesPending = false;
    JointsReset();
    g_plush = nullptr;
    g_lastStreamed = PeerRagdollStreamed{};
    for (bool& e : g_ev) e = false;
    coop::RemotePlayer& p = Puppet();
    if (spec.snapshot && p.valid() && !p.IsRagdollDisplayed()) {
        void* const own = Pup::GetNativeBodyMeshComponent(p.actor());
        ue_wrap::FRotator rot{};
        g_haveSnap = own && E::GetComponentRelativeTransform(own, g_snapLoc, rot);
    }
}

void ViewReset() {
    g_phase = Phase::Off;
    g_motionJudged = g_restJudged = 0;
}

bool ViewRestNeverJudged() { return g_motionJudged > 0 && g_restJudged == 0; }

bool ViewTake(ViewEvent e) {
    const bool r = g_ev[static_cast<int>(e)];
    g_ev[static_cast<int>(e)] = false;
    return r;
}

bool ViewFalling() { return g_phase == Phase::Falling; }

void* ViewMesh() { return g_phase == Phase::Falling ? Puppet().OwnFallenMesh() : nullptr; }

void ViewTick() {
    if (g_phase == Phase::Off || Finished()) return;
    const uint64_t now = NowMs();
    coop::RemotePlayer& p = Puppet();
    if (!p.valid()) {
        if (g_phase != Phase::WaitRise) Invalid("the sender's puppet went away mid-fall");
        else if (now - g_armMs > kRiseBoundMs) Invalid("no rise within %llu s: the sender's puppet never stood", static_cast<unsigned long long>(kRiseBoundMs / 1000));
        return;
    }
    switch (g_phase) {
    case Phase::WaitRise:
        if (p.FlopComponent()) {
            if (!DecideRise()) return;
            g_phase = Phase::Falling;
            g_risenMs = now;
            Raise(ViewEvent::Risen);
        } else if (p.IsRagdollDisplayed()) {
            if (g_activeMs == 0) g_activeMs = now;
            if (now - g_activeMs > kRiseWaitMs) Invalid("the rise did not complete %llu ms after the edge", static_cast<unsigned long long>(kRiseWaitMs));
        } else if (g_activeMs != 0) {
            Invalid("the rise was given up before it showed (see the PeerRagdoll lines)");
        } else if (g_s.lyingAtArm && now - g_armMs > kLyingAtArmMs) {
            // The pose stream's ragdoll bit starts the display (RemotePlayer::IsRagdollDisplayed); none within the window means
            // the sender is not down, so the join was never staged.
            Invalid("%s got up before the viewer armed (staging): no pose with the ragdoll bit within %llu ms of arming",
                    g_s.slot == 0 ? "the host" : "the lying peer", static_cast<unsigned long long>(kLyingAtArmMs));
        } else if (now - g_armMs > kRiseBoundMs) {
            Invalid("no rise within %llu s of the viewer being armed", static_cast<unsigned long long>(kRiseBoundMs / 1000));
        }
        break;
    case Phase::Falling:
        if (!p.IsRagdollDisplayed() || !p.FlopComponent()) {
            if (!DecideEnd(now)) return;
            g_phase = Phase::WaitRecover;
            g_endMs = now;
            g_posesAtEnd = PosesOf(g_s.slot);
            g_recoverTicks = 0;
            Raise(ViewEvent::Ended);
        } else {
            SampleFall(p.OwnFallenMesh(), now);
            // The bound is INVALID: a follow whose rest latch never stayed closed for the window has nothing to be judged on.
            if (!Finished() && g_s.settle && !g_enoughSaid && now - g_risenMs > kSettleBoundMs)
                Invalid("the fall never settled within %llu s (the follow's rest latch, the sender under %.0f cm/s, never held for %llu s)",
                        static_cast<unsigned long long>(kSettleBoundMs / 1000), static_cast<double>(kRestCms),
                        static_cast<unsigned long long>(kRestWindowMs / 1000));
        }
        break;
    case Phase::WaitRecover:
        // A few ticks on: the outfit follows the body's meshes once a tick, after the display ended.
        if (++g_recoverTicks > 5 && PosesOf(g_s.slot) > g_posesAtEnd) {
            if (!DecideRecover()) return;
            g_phase = Phase::Off;
            Raise(ViewEvent::Recovered);
        } else if (now - g_endMs > kRecoverBoundMs) {
            Invalid("no pose from the sender within %llu s of the end", static_cast<unsigned long long>(kRecoverBoundMs / 1000));
        }
        break;
    case Phase::Off: break;
    }
}

}  // namespace coop::dev::ragdoll_body_drill::detail
