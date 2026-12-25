// coop/props/active_drive.h -- the DELAYED SNAPSHOT INTERPOLATION primitive.
//
// One implementation of one concept, shared by the three pose streams that drive a local actor from a remote peer's
// transform. A drive keeps its last few poses with their arrival times and shows the copy two of its stream's pose
// intervals behind them, between the two round that moment, on a clock of its own; a stopped stream is reached and
// held. The shape is MTA's (CClientVehicle::UpdateTargetPosition) and Source's (a render time behind the newest sample).
//
// THREE consumers, same primitive:
//   * remote_prop_drive.cpp -- a std::array<ActiveDrive, kMaxPeers> g_drives, ONE per peer slot,
//                        each client kinematically driving its own held prop.
//   * prop_drive_stream.cpp -- a std::unordered_map<eid, Drive>, ONE per prop the host streams.
//   * trash_clump_pose_stream.cpp -- a std::unordered_map<eid, ActiveDrive>, ONE per
//                        host-driven trash clump.
// All feed BeginLerpToPose (record a pose) and AdvanceLerp (show, EVERY tick and every frame between two,
// coop/session/frame_step). GAME-THREAD only: SetActorLocationAndRotation is a UFunction dispatch.

#pragma once

#include "ue_wrap/engine/engine.h"      // SetActorLocationAndRotation
#include "ue_wrap/engine/engine_attach.h"  // TryGetRootPoseRaw
#include "ue_wrap/core/reflection.h"  // IsLive
#include "ue_wrap/core/types.h"       // FVector / FRotator

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::active_drive {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// A copy is shown two of its stream's pose intervals behind its poses, as Source renders cl_interp_ratio (2) send
// intervals behind (cdll_bounded_cvars.cpp:134), so one late or lost pose is ridden out. The interval is the one the
// stream really has, averaged over its arrivals: poses leave on ticks and share a send's rows, so it is 17 ms for a
// held prop and 50 ms for each of 24 rolling clumps. A gap past kStopGapMs is a stop, not a rate.
constexpr float    kFirstIntervalMs = 1000.f / 60.f;  // until the arrivals say otherwise
constexpr float    kIntervalWeight  = 0.05f;          // of one arrival's gap in the average
constexpr uint64_t kStopGapMs       = 250;
constexpr float    kMinDelayMs      = 35.f;           // two sends of 60 a second, rounded up
constexpr float    kMaxDelayMs      = 200.f;
constexpr int      kSlidePoses      = 8;       // seven gaps, more than the two the delay spans at a steady rate
constexpr float    kSnapDist        = 500.f;   // 5 m: a pose further from the newest than this is set, not slid to
constexpr float    kSnapDistSq      = kSnapDist * kSnapDist;
// The write gate: a step below both is not written, and accumulates until one is crossed. At 240 frames a second a
// carry over 12 cm/s moves on each frame.
constexpr float    kLerpEpsLocSq  = 0.05f * 0.05f;  // 0.05 cm
constexpr float    kLerpEpsRotDeg = 0.1f;           // the angle between the two orientations, degrees
// Moved away: where the copy is, farther than either of these from where it was last written (MovedAway).
constexpr float    kMovedAwaySq   = 1.f * 1.f;      // 1 cm
constexpr float    kMovedAwayDeg  = 1.f;

// One received pose and when it arrived.
struct PoseSample {
    uint64_t          ms = 0;
    ue_wrap::FVector  loc{};
    ue_wrap::FRotator rot{};
};

// The last kSlidePoses of them, 0 the oldest; no heap.
struct PoseRing {
    PoseSample at[kSlidePoses];
    int head = 0;    // the oldest's place in `at`
    int count = 0;

    const PoseSample& Get(int i) const { return at[(head + i) % kSlidePoses]; }
    const PoseSample& Newest() const { return Get(count - 1); }
    void Clear() { head = count = 0; }
    // A pose of the newest one's millisecond replaces it.
    void Push(const PoseSample& p) {
        if (!count || Newest().ms != p.ms) {
            if (count == kSlidePoses) head = (head + 1) % kSlidePoses;
            else ++count;
        }
        at[(head + count - 1) % kSlidePoses] = p;
    }
};

// State of one driven actor. `actor` is the LOCAL actor pointer (a mirror in this
// process). lastKey/lastEid cache the identity the per-slot receiver resolved (so a same-Key
// PropPose skips the GUObjectArray walk); the per-eid carry stream uses lastEid only.
struct ActiveDrive {
    void*        actor = nullptr;
    int32_t      actorIdx = -1;  // GUObjectArray index at grab time. IsLiveByIndex guard for
                                 // the teardown release paths: a recycled slot passes plain
                                 // IsLive and the release UFunction call then lands on the
                                 // foreign occupant, which is fatal in setRainProperties.
    void*        mesh = nullptr;

    // The drive's actor SLOT-VALIDATED through actorIdx; a bare IsLive on the cached `actor`
    // accepts a recycled slot. nullptr when unset or dead/recycled.
    void* LiveActor() const {
        return ue_wrap::reflection::IsLiveByIndex(actor, actorIdx) ? actor : nullptr;
    }

    std::string  lastKey;        // ASCII (the Aprop_C save UUID format); empty for a clump
    uint32_t     lastEid = 0;    // Prop Element id identity for the non-keyable clump
    uint64_t     lastApplyMs = 0;
    // A host-authoritative trash mirror: NO stream-stop timeout-release. A network gap mid-carry
    // must FREEZE it at its last pose, never drop it to physics -- the carry ends ONLY on an
    // explicit reliable edge (OnRelease throw / OnConvert ToPile / disconnect). Anything else
    // Aprop_C held item keeps the 500 ms timeout (no such reliable end-of-carry guarantee).
    bool         isTrashMirror = false;
    PoseRing          ring;           // empty: the next pose is set, not slid to
    float             intervalMs = kFirstIntervalMs;  // the pose interval, averaged over this ring's arrivals
    uint64_t          shownMs = 0;    // the moment last shown, which never goes back
    ue_wrap::FVector  renderedLoc{};  // the transform last written
    ue_wrap::FRotator renderedRot{};
};

inline uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The turn `t` of the way from `a` to `b` (0 to 1), by the shorter quaternion arc: a held prop is turned freely, and
// near pitch 90 two close rotations have far yaw and roll, so a blend axis by axis swings wide of both. At 0 and 1 the
// pose's own rotator is returned.
inline ue_wrap::FRotator TurnAt(const ue_wrap::FRotator& a, const ue_wrap::FRotator& b, float t) {
    if (t <= 0.f) return a;
    if (t >= 1.f) return b;
    float qa[4], qb[4], q[4];
    E::RotatorToQuat(a.Pitch, a.Yaw, a.Roll, qa[0], qa[1], qa[2], qa[3]);
    E::RotatorToQuat(b.Pitch, b.Yaw, b.Roll, qb[0], qb[1], qb[2], qb[3]);
    E::QuatBlend(qa, qb, t, q);
    return E::QuatToRotator(q[0], q[1], q[2], q[3]);
}

// How far behind its poses the drive shows the copy.
inline uint64_t SlideDelayMs(const ActiveDrive& d) {
    return static_cast<uint64_t>(std::clamp(2.f * d.intervalMs, kMinDelayMs, kMaxDelayMs));
}

// The moment the drive shows at `nowMs`: the delay before it, and never one earlier than it has shown, so a delay that
// grows holds the copy instead of stepping it back.
inline uint64_t MomentAt(const ActiveDrive& d, uint64_t nowMs) {
    const uint64_t delay = SlideDelayMs(d);
    return std::max(d.shownMs, nowMs > delay ? nowMs - delay : uint64_t{0});
}

// Record a pose received at `nowMs`. The first of an empty ring starts the interval over; each later arrival moves it.
// A copy that rests on the newest pose (the moment now shown is past it) gets that pose again as of that moment, so it
// slides to the new one from where it stands.
inline void AddPose(ActiveDrive& d, uint64_t nowMs, const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot) {
    PoseRing& ring = d.ring;
    if (!ring.count) {
        d.intervalMs = kFirstIntervalMs;
        d.shownMs = 0;
    } else {
        const uint64_t gap = nowMs - ring.Newest().ms;
        if (gap <= kStopGapMs) d.intervalMs += kIntervalWeight * (static_cast<float>(gap) - d.intervalMs);
        const uint64_t moment = MomentAt(d, nowMs);
        if (ring.Newest().ms < moment) {
            const PoseSample rest{moment, ring.Newest().loc, ring.Newest().rot};
            ring.Push(rest);
        }
    }
    ring.Push(PoseSample{nowMs, loc, rot});
}

// The pose of `moment` from a ring that holds at least one, between the two poses round it. Past the newest it is the
// newest, before the oldest the oldest.
inline PoseSample SampleRing(const PoseRing& ring, uint64_t moment) {
    if (moment >= ring.Newest().ms) return ring.Newest();
    int i = ring.count - 1;
    while (i > 0 && ring.Get(i - 1).ms > moment) --i;
    const PoseSample& b = ring.Get(i);
    if (i == 0) return b;
    const PoseSample& a = ring.Get(i - 1);
    const float t = static_cast<float>(moment - a.ms) / static_cast<float>(b.ms - a.ms);
    return PoseSample{moment,
                      {a.loc.X + (b.loc.X - a.loc.X) * t, a.loc.Y + (b.loc.Y - a.loc.Y) * t,
                       a.loc.Z + (b.loc.Z - a.loc.Z) * t},
                      TurnAt(a.rot, b.rot, t)};
}

// The pose shown at `nowMs`, by a drive that holds at least one; the moment it is of is kept.
inline PoseSample ShowAt(ActiveDrive& d, uint64_t nowMs) {
    d.shownMs = MomentAt(d, nowMs);
    return SampleRing(d.ring, d.shownMs);
}

// Reset a drive to idle. ONE implementation -- every clear site funnels here, so the lerp + trash
// state can never be left half-cleared (RULE 2). Does NOT touch physics; the caller decides
// whether to re-enable simulation (a release) or leave it off (a stick / a freeze).
inline void ResetDriveState(ActiveDrive& d) {
    d.actor      = nullptr;
    d.actorIdx   = -1;
    d.mesh       = nullptr;
    d.lastKey.clear();
    d.lastEid    = 0;
    d.isTrashMirror = false;
    d.ring.Clear();   // a re-acquire sets its first pose
}

// Record a new pose (world loc + rot) of the drive's stream. The first pose of an identity, or one a long way from the
// newest (a teleport, a gap across the map), is set at once; any other is slid to. Game thread. (Decoupled from any wire
// struct so BOTH the PropPose receiver and the TrashCarryPose receiver feed it.)
inline void BeginLerpToPose(ActiveDrive& d, const ue_wrap::FVector& nloc,
                            const ue_wrap::FRotator& nrot, uint64_t nowMs) {
    bool set = !d.ring.count;
    if (!set) {
        // From the newest pose received, not from the shown transform, which runs behind it.
        const ue_wrap::FVector& last = d.ring.Newest().loc;
        const float dx = nloc.X - last.X, dy = nloc.Y - last.Y, dz = nloc.Z - last.Z;
        set = (dx * dx + dy * dy + dz * dz) > kSnapDistSq;
    }
    if (set) d.ring.Clear();
    AddPose(d, nowMs, nloc, nrot);
    if (!set) return;
    d.renderedLoc = nloc;
    d.renderedRot = nrot;
    if (void* a = d.LiveActor()) {
        E::SetActorLocationAndRotation(a, nloc, nrot);
    }
}

// Whether two transforms are within the write gate's epsilons of each other.
inline bool WithinLerpEps(const ue_wrap::FVector& a, const ue_wrap::FRotator& ar, const ue_wrap::FVector& b,
                          const ue_wrap::FRotator& br) {
    const float dl = (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
    return dl < kLerpEpsLocSq && E::RotatorAngleDeg(ar, br) < kLerpEpsRotDeg;
}

// Whether the slide still has a way to go: a pose is held and the written transform is short of the newest one. It says
// nothing of where the copy is (MovedAway).
inline bool LerpInFlight(const ActiveDrive& d) {
    return d.ring.count && !WithinLerpEps(d.renderedLoc, d.renderedRot, d.ring.Newest().loc, d.ring.Newest().rot);
}

// Whether the copy stands away from where the drive last wrote it: the game moved it (the base computer's reset puts its
// parts back). Nothing announces a plain location write, so the place is read, from memory with no engine call; one off by
// more than the bound is written back (Astray::PutBack). A pose that does not read (an attached root, an unresolved offset)
// is not moved. Game thread.
inline bool MovedAway(const ActiveDrive& d, void* actor) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    if (!E::TryGetRootPoseRaw(actor, at, turn)) return false;
    const float dx = at.X - d.renderedLoc.X, dy = at.Y - d.renderedLoc.Y, dz = at.Z - d.renderedLoc.Z;
    return dx * dx + dy * dy + dz * dz > kMovedAwaySq || E::RotatorAngleDeg(turn, d.renderedRot) > kMovedAwayDeg;
}

// What a drive at rest does with a copy that is not where it was last written. Only a drive that is over when its copy has
// another mover may put it back: one that outlives its use would pull the copy out of the next hand.
enum class Astray { Leave, PutBack };

// Write the copy where the delayed clock now stands (called EVERY tick and frame, not only on a new pose). No-op without
// a pose or a live actor. Game thread.
inline void AdvanceLerp(ActiveDrive& d, uint64_t nowMs, Astray astray) {
    if (!d.ring.count) return;
    void* const a = d.LiveActor();
    if (!a) return;
    const PoseSample shown = ShowAt(d, nowMs);
    // Dirty-gate: skip the write (a ParamFrame heap alloc + ProcessEvent) when neither position nor orientation moved beyond
    // an epsilon since the LAST WRITTEN transform and the copy still stands there, or is not this drive's to put back.
    if (WithinLerpEps(shown.loc, shown.rot, d.renderedLoc, d.renderedRot) &&
        (astray == Astray::Leave || !MovedAway(d, a)))
        return;
    E::SetActorLocationAndRotation(a, shown.loc, shown.rot);
    d.renderedLoc = shown.loc;
    d.renderedRot = shown.rot;
}

// Write the copy where the drive last showed it, at once and however little it moved: for a copy the game's physics had
// taken and the caller has just parked again (and for SettleAtNewest). AdvanceLerp writes a resting copy only past MovedAway's
// bound, and only for a drive that puts it back. Game thread.
inline void WriteShown(const ActiveDrive& d) {
    if (!d.ring.count) return;
    void* const a = d.LiveActor();
    if (!a) return;
    E::SetActorLocationAndRotation(a, d.renderedLoc, d.renderedRot);
}

// Write the newest pose where the slide has not reached it, for a drive that ends with no pose of its own: the copy
// lets go from the last pose, not from short of it. The caller asks first that no other owner has the copy. Game thread.
inline void SettleAtNewest(ActiveDrive& d) {
    if (!LerpInFlight(d)) return;
    d.renderedLoc = d.ring.Newest().loc;
    d.renderedRot = d.ring.Newest().rot;
    WriteShown(d);
}

// The boot selftest of the slide, on drives and rotators with no actor: a steady motion with uneven arrivals or a slow
// rate neither stands nor steps back, a pose after a gap is slid to, a stopped stream is held, the ends are exact; a turn
// past pitch 90 stays between its ends, a yaw across 180 goes through it, one orientation written two ways is no turn.
bool RunSlideSelftest();

}  // namespace coop::active_drive
