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
// held prop and 50 ms for each of 24 rolling clumps. A gap past kStopGapMs is a stop, not a rate -- except on a drive
// marked slowRate (the drive stream's): there a gap up to kSlowGapMaxMs after a pose that moved is the rate, for a few
// hundred props that share the host's send and each get a few poses a second.
constexpr float    kFirstIntervalMs = 1000.f / 60.f;  // until the arrivals say otherwise
constexpr float    kIntervalWeight  = 0.05f;          // of one arrival's gap in the average
constexpr uint64_t kStopGapMs       = 250;
constexpr float    kMinDelayMs      = 35.f;           // two sends of 60 a second, rounded up
constexpr float    kMaxDelayMs      = 200.f;
constexpr uint64_t kSlowGapMinMs    = 100;            // a gap up to this keeps kIntervalWeight
constexpr uint64_t kSlowGapMaxMs    = 1000;           // a longer one is a stop
constexpr float    kSlowWeight      = 0.3f;           // of a slow gap once one has set the average (NoteGap)
constexpr float    kSlowMaxDelayMs  = 1000.f;         // two gaps of 500 ms: some 480 props on the host's 960 rows a second
constexpr int      kSlidePoses      = 8;       // seven gaps, more than the two the delay spans at a steady rate
constexpr float    kSnapDist        = 500.f;   // 5 m: a pose further from the newest than this is set, not slid to
constexpr float    kSnapDistSq      = kSnapDist * kSnapDist;
// The write gate: a step below both is not written, and accumulates until one is crossed. At 240 frames a second a
// carry over 12 cm/s moves on each frame.
constexpr float    kLerpEpsLocSq  = 0.05f * 0.05f;  // 0.05 cm
constexpr float    kLerpEpsRotDeg = 0.1f;           // the angle between the two orientations, degrees
// The same gate where hundreds of copies move at once and the caller asks for it (crowded).
constexpr float    kCrowdEpsLocSq  = 0.4f * 0.4f;   // 0.4 cm
constexpr float    kCrowdEpsRotDeg = 0.4f;
// Moved away: where the copy is, farther than either of these from where it was last written (MovedAway).
constexpr float    kMovedAwaySq   = 1.f * 1.f;      // 1 cm
constexpr float    kMovedAwayDeg  = 1.f;

// One received pose and when it arrived.
struct PoseSample {
    uint64_t          ms = 0;
    ue_wrap::FVector  loc{};
    ue_wrap::FRotator rot{};
    bool              moved = false;  // its author's copy was moving when it was read (read on a slowRate drive)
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
    R::SlotId      actorIdx;  // its slot and serial at grab time. IsLiveAt guard for
                                 // the teardown release paths: a recycled slot passes plain
                                 // IsLive and the release UFunction call then lands on the
                                 // foreign occupant, which is fatal in setRainProperties.
    void*        mesh = nullptr;

    // The drive's actor SLOT-VALIDATED through actorIdx; a bare IsLive on the cached `actor`
    // accepts a recycled slot. nullptr when unset or dead/recycled.
    void* LiveActor() const {
        return ue_wrap::reflection::IsLiveAt(actor, actorIdx) ? actor : nullptr;
    }

    std::string  lastKey;        // ASCII (the Aprop_C save UUID format); empty for a clump
    uint32_t     lastEid = 0;    // Prop Element id identity for the non-keyable clump
    uint64_t     lastApplyMs = 0;
    // A host-authoritative trash mirror: NO stream-stop timeout-release. A network gap mid-carry
    // must FREEZE it at its last pose, never drop it to physics -- the carry ends ONLY on an
    // explicit reliable edge (OnRelease throw / OnConvert ToPile / disconnect). Anything else
    // Aprop_C held item keeps the 500 ms timeout (no such reliable end-of-carry guarantee).
    bool         isTrashMirror = false;
    bool         slowRate = false;    // the drive stream's: a slow run of moving poses is its rate (AddPose)
    uint8_t      quickRun = 0;        // quick gaps in a row since the last slow one, up to 2 (NoteGap)
    uint8_t      slowRun = 1;         // slow gaps in a row, up to 3; a fresh ring counts as after one (NoteGap)
    PoseRing          ring;           // empty: the next pose is set, not slid to
    float             intervalMs = kFirstIntervalMs;  // the pose interval, averaged over this ring's arrivals
    uint64_t          shownMs = 0;    // the moment last shown, which never goes back
    uint64_t          shownAtMs = 0;  // when it was shown (a slowRate drive's clock runs from it)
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
    return static_cast<uint64_t>(std::clamp(2.f * d.intervalMs, kMinDelayMs, d.slowRate ? kSlowMaxDelayMs : kMaxDelayMs));
}

// The moment the drive shows at `nowMs`: the delay before it, and never one earlier than it has shown, so a delay that
// grows holds the copy instead of stepping it back. A slowRate drive's delay grows by hundreds of ms, which would be a
// stand to see: its clock goes at half speed up to the newest pose instead, and at no more than double when it shrinks.
inline uint64_t MomentAt(const ActiveDrive& d, uint64_t nowMs) {
    const uint64_t delay = SlideDelayMs(d);
    const uint64_t moment = nowMs > delay ? nowMs - delay : uint64_t{0};
    if (!d.slowRate || !d.shownMs || !d.ring.count || nowMs < d.shownAtMs) return std::max(d.shownMs, moment);
    const uint64_t since = nowMs - d.shownAtMs;
    const uint64_t least = std::max(d.shownMs, std::min(d.shownMs + since / 2, d.ring.Newest().ms));
    return std::clamp(moment, least, std::max(least, d.shownMs + since * 2));
}

// The interval after a gap between two arrivals; `moved` says the pose before the gap was moving. One slow gap among
// quick ones is a late or a lost pose and is weighed as on any drive; the second in a row, or a fresh ring's first, is
// the stream's rate and sets the interval at once, and those after it move it by kSlowWeight. The second quick gap in a
// row after a slow rate sets it back as fast: a prop that crept and then falls is not shown falling a second late.
inline void NoteGap(ActiveDrive& d, uint64_t gap, bool moved) {
    const float g = static_cast<float>(gap);
    if (d.slowRate && moved && gap > kSlowGapMinMs && gap <= kSlowGapMaxMs) {
        d.quickRun = 0;
        if (d.slowRun < 3) ++d.slowRun;
        if (d.slowRun == 2) d.intervalMs = g;
        if (d.slowRun == 3) d.intervalMs += kSlowWeight * (g - d.intervalMs);
        if (d.slowRun >= 2) return;
    } else {
        const bool quick = gap <= kSlowGapMinMs;
        d.slowRun = quick ? 0 : 1;   // after a stop the ring is as good as fresh
        d.quickRun = quick ? static_cast<uint8_t>(std::min(d.quickRun + 1, 2)) : 0;
        if (d.slowRate && d.quickRun == 2 && d.intervalMs > static_cast<float>(kSlowGapMinMs)) {
            d.intervalMs = g;
            return;
        }
    }
    if (gap <= kStopGapMs) d.intervalMs += kIntervalWeight * (g - d.intervalMs);
}

// Record a pose received at `nowMs`. The first of an empty ring starts the interval over; each later arrival moves it.
// A copy that rests on the newest pose (the moment now shown is past it) gets that pose again as of that moment, so it
// slides to the new one from where it stands.
inline void AddPose(ActiveDrive& d, uint64_t nowMs, const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot,
                    bool moved = false) {
    PoseRing& ring = d.ring;
    if (!ring.count) {
        d.intervalMs = kFirstIntervalMs;
        d.slowRun = 1;
        d.quickRun = 0;
        d.shownMs = 0;
    } else {
        NoteGap(d, nowMs - ring.Newest().ms, ring.Newest().moved);
        const uint64_t moment = MomentAt(d, nowMs);
        if (ring.Newest().ms < moment) {
            const PoseSample rest{moment, ring.Newest().loc, ring.Newest().rot};
            ring.Push(rest);
        }
    }
    ring.Push(PoseSample{nowMs, loc, rot, moved});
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
    d.shownAtMs = nowMs;
    return SampleRing(d.ring, d.shownMs);
}

// Reset a drive to idle. ONE implementation -- every clear site funnels here, so the lerp + trash
// state can never be left half-cleared (RULE 2). Does NOT touch physics; the caller decides
// whether to re-enable simulation (a release) or leave it off (a stick / a freeze).
inline void ResetDriveState(ActiveDrive& d) {
    d.actor      = nullptr;
    d.actorIdx   = {};
    d.mesh       = nullptr;
    d.lastKey.clear();
    d.lastEid    = 0;
    d.isTrashMirror = false;
    d.slowRate = false;
    d.ring.Clear();   // a re-acquire sets its first pose
}

// Record a new pose (world loc + rot) of the drive's stream. The first pose of an identity, or one a long way from the
// newest (a teleport, a gap across the map), is set at once; any other is slid to. Game thread. (Decoupled from any wire
// struct so BOTH the PropPose receiver and the TrashCarryPose receiver feed it.)
inline void BeginLerpToPose(ActiveDrive& d, const ue_wrap::FVector& nloc,
                            const ue_wrap::FRotator& nrot, uint64_t nowMs, bool moved = false) {
    bool set = !d.ring.count;
    if (!set) {
        // From the newest pose received, not from the shown transform, which runs behind it.
        const ue_wrap::FVector& last = d.ring.Newest().loc;
        const float dx = nloc.X - last.X, dy = nloc.Y - last.Y, dz = nloc.Z - last.Z;
        set = (dx * dx + dy * dy + dz * dz) > kSnapDistSq;
    }
    if (set) d.ring.Clear();
    AddPose(d, nowMs, nloc, nrot, moved);
    if (!set) return;
    d.renderedLoc = nloc;
    d.renderedRot = nrot;
    if (void* a = d.LiveActor()) {
        E::SetActorLocationAndRotation(a, nloc, nrot);
    }
}

// Whether two transforms are within the write gate's epsilons of each other.
inline bool WithinLerpEps(const ue_wrap::FVector& a, const ue_wrap::FRotator& ar, const ue_wrap::FVector& b,
                          const ue_wrap::FRotator& br, bool crowded = false) {
    const float dl = (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
    return dl < (crowded ? kCrowdEpsLocSq : kLerpEpsLocSq) &&
           E::RotatorAngleDeg(ar, br) < (crowded ? kCrowdEpsRotDeg : kLerpEpsRotDeg);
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
// a pose or a live actor. `crowded` widens the write gate (kCrowdEpsLocSq). Game thread.
inline void AdvanceLerp(ActiveDrive& d, uint64_t nowMs, Astray astray, bool crowded = false) {
    if (!d.ring.count) return;
    void* const a = d.LiveActor();
    if (!a) return;
    const PoseSample shown = ShowAt(d, nowMs);
    // Dirty-gate: skip the write (a ParamFrame heap alloc + ProcessEvent) when neither position nor orientation moved beyond
    // an epsilon since the LAST WRITTEN transform and the copy still stands there, or is not this drive's to put back.
    if (WithinLerpEps(shown.loc, shown.rot, d.renderedLoc, d.renderedRot, crowded) &&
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
// On a slowRate drive: a pose every 330 ms settles, a stop stays a stop, one lost pose is ridden out, the crowded gate.
bool RunSlideSelftest();

}  // namespace coop::active_drive
