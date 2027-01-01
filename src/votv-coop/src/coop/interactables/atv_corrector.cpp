// coop/interactables/atv_corrector.cpp -- see coop/interactables/atv_corrector.h. The corrector
// for an ATV this peer does not author: a velocity bias between packets, a step of the whole rig
// where its wheels hold it, a cut when the error is too far to converge, and nothing at all while
// the author is parked.

#include "coop/interactables/atv_corrector.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/net/protocol.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_rig.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::atv_corrector {

namespace A = ue_wrap::atv;
namespace Rig = ue_wrap::atv_rig;
using ue_wrap::FVector;
using ue_wrap::FRotator;
using coop::atv_sync::AtvEntry;
using coop::atv_sync::NowMs;
using coop::atv_sync::Len;

namespace {

// The warp distance is speed-scaled, after MTA's CClientVehicle, but sized off the measured
// rig: the ATV is about 2 m long and its native suspension travel is a few centimetres, so 2 m
// plus half a second of travel is too far apart to close smoothly.
constexpr float kWarpBaseCm     = 200.f;
constexpr float kWarpPerSpeedS  = 0.5f;
constexpr float kWarpAngleDeg   = 45.f;   // orientation alone can justify a warp: a body can spin in place
constexpr float kCorrDeadbandCm = 5.f;    // inside this, the wire velocity alone is the correction
constexpr float kCorrMaxCmS     = 400.f;  // bound the corrective term: it must nudge, never launch
// The corrective velocity closes kCorrGain of the remaining error by the time the next packet
// is due, over the measured interval since the last one. A fixed window cannot: this lane has
// two cadences (50 ms authored, 200 ms idle), and an error over a fixed 0.1 s held for 200 ms
// travels twice the error, overshoots and oscillates at constant amplitude, which looks
// exactly like the jitter this exists to remove. A gain below 1 over the real interval
// converges geometrically at any cadence.
constexpr float kCorrGain     = 0.5f;
// The corrector must converge or cut. A velocity nudge corrects a moving body and is powerless
// against a resting one: a mirror that came to rest 40 cm below the host's, both still, sees
// a 20 cm/s upward nudge erased by gravity in 20 ms, and the error stands. So the corrector
// watches itself: if the distance stops shrinking while still outside the deadband, the nudge
// is not working and it stops pretending. Cadence-independent by construction, counting
// packets in which the error failed to shrink, with no threshold on velocity, the quantity
// that was lying about whether convergence was possible.
constexpr float kStallShrinkFrac  = 0.95f;  // "shrank" = at least 5% closer than last packet
constexpr int   kStallWarpPackets = 5;      // 250 ms on the drive lane, 1 s on the idle one
// At rest, do not touch it at all. On a parked ATV the author reports zero velocity and one
// steady height while the mirror falls, free fall over about a second, comes to rest a few
// tens of centimetres low and stays; cut back to the author's pose, it falls again within
// half a second, every time. The only thing the nudge does to a mirror between packets is
// write its root's physics velocity, and writing a velocity wakes a settled body. This is not
// the velocity test the stall arm rejects: that one asks whether a nudge can close a gap,
// where the mirror's own velocity says nothing; this asks whether the author is moving, and
// if it is not there is no velocity to mirror and the write is the only thing left that can
// cause the fall. MTA's unoccupied-vehicle sync carries a sync-velocity bit set only when the
// velocity is non-negligible, and the receiver writes the speed only under it; the divergence
// is that they spend a wire bit and we test the received value, since our payload is
// fixed-layout and a value cannot be lied about independently of its pose. Their threshold is
// not ported (its units are established nowhere in the vendored tree); ours comes from our
// logs: a parked author reports 0, a coasting one a few cm/s, a driven one hundreds.
constexpr float kRestLinCmS  = 5.f;
constexpr float kRestAngDegS = 5.f;
// Under this the copy's braked wheels hold it against any velocity its root is given: an author that crawls to its halt at 6 cm/s
// left the copy behind until the stall arm cut it 7 cm, once a second, under its passengers' eyes. So a slow author is followed
// by place: the whole rig is stepped toward it each packet, never more than a step the eye takes for motion. MTA's per-frame
// slice of the position error, which a rig can take since it is placed whole.
constexpr float kSlowLinCmS  = 30.f;
constexpr float kCrawlAwayCm = 1.f;     // an author at rest by its speed that got this far from where it stood crawls; its jitter does not
constexpr float kSlowBandCm  = 0.25f;   // nearer than this it is left alone
constexpr float kSlowStepCm  = 2.f;     // what a packet closes of the error, over the way the author itself went
constexpr float kSlowTurnDeg = 2.f;     // and of each angle
constexpr float kStepReachCm = 50.f;    // a copy that stalled this near its author, at any speed, is stepped too; farther off it is cut
// How many times a resting mirror is re-placed before admitting the pose lane cannot hold it:
// three distinguishes settled from cannot-settle-here, and past that the difference is under
// the vehicle, where saying so beats teleporting forever.
constexpr int   kRestMaxReplaces = 3;
// Within this long. A rest episode is a stretch of packets in which the author does not move,
// and counting consecutive ones cannot bound it: a re-place puts the rig exactly on the
// author's pose, so the next packet is the one most likely in band, which resets the count.
// Bounded per episode the diagnostic is reached; bounded by consecutive packets, an error
// re-crossing the deadband every other packet would teleport forever without it.
constexpr uint64_t kRestEpisodeMs = 10000;
// A copy that settled this near after its re-places stays there: its suspension sags a few cm off the author's (5 to 6 in
// play), and a new episode every 10 s would jolt a parked ATV for as long as it stands.
constexpr float kRestSagCm = 10.f;

constexpr uint64_t kCorrMinDtMs = 20;    // a burst must not manufacture a huge corrective velocity
constexpr uint64_t kCorrMaxDtMs = 1000;  // a long gap must not manufacture a vanishing one

// Ceilings for a velocity that arrives over the wire, well above anything the vehicle reaches
// (its own speed_turbo is 3200), so a real throw or fall lands intact.
constexpr float kMaxWireLinCmS  = 20000.f;
constexpr float kMaxWireAngDegS = 3600.f;

FVector ClampVelocity(const FVector& v, float maxMag) {
    const float m = Len(v);
    if (!(m > maxMag)) return v;   // inverted, so the property holds against a NaN
    const float k = maxMag / m;
    return FVector{ v.X * k, v.Y * k, v.Z * k };
}

uint64_t g_warps = 0;        // diagnostic counters: a corrector nobody can see is one nobody can falsify
uint64_t g_corrs = 0;
uint64_t g_stallWarps = 0;   // ...and specifically: how often the nudge had to give up
uint64_t g_slowSteps = 0;    // ...and how often a slow author was followed by place
uint64_t g_restPlaces = 0;   // ...and how often a PARKED author's pose had to be re-placed

// The value the lane acts on, logged where it is written: the received wire velocity at the
// instant the corrector acts, since a mirror sinking the moment it stops authoring cannot be
// explained from a log that samples each peer's own root velocity at another time.
// Rate-limited to about 1 Hz for the routine case; every cut logs unconditionally, since the
// cut is the instant in question.
uint64_t g_lastSampleLogMs = 0;
constexpr uint64_t kSampleLogMs = 1000;

// The nudge's write. A parked author's mirror takes the angular component alone: a linear write every packet would push a body that
// already rests. The two components have their own gates, since a parked author may still rock.
void WriteMirrorVelocity(void* actor, const FVector& lin, const FVector& ang, bool linAtRest) {
    if (linAtRest) {
        ue_wrap::engine::SetActorRootPhysicsAngularVelocity(actor, ang);
        return;
    }
    ue_wrap::engine::SetActorRootPhysicsVelocity(actor, lin, ang);
}

// A cut: the whole rig put on the author's pose with the author's velocity. A placement keeps what each body had, so a
// mirror cut again and again on a slope kept every fall between two packets and gathered 23 m/s in six seconds beside a parked
// author. False when the rig could not be placed: the authority's velocity is then not written onto a body still in
// the wrong place, which would only carry it farther off.
// `braked`: its axle goes to the angle the brake holds it at, or the copy rolls off the pose to get there.
bool Cut(void* actor, const FVector& pos, const FRotator& rot, const FVector& lin, const FVector& ang, bool braked) {
    namespace DE = coop::atv_drill_events;
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::atv_cut_drill);
    static const bool keepSpeed = red == "keep_speed", atAxles = red == "axle_wheels";   // [dev] the cut drill's reds
    const float before = DE::On() ? Rig::FastestBody(actor) : 0.f;
    const int32_t axleBefore = DE::On() ? static_cast<int32_t>(Rig::AxleOffBrake(actor)) : 0;
    if (!(atAxles ? Rig::TeleportRigAtAxles(actor, pos, rot) : Rig::TeleportRig(actor, pos, rot, braked))) return false;
    if (!keepSpeed && !Rig::SetRigVelocity(actor, lin, ang)) {
        static bool sSaid = false;
        if (!sSaid) UE_LOGW("atv: a body of the rig took no velocity at a cut -- it keeps the motion it had");
        sSaid = true;
    }
    if (DE::On()) DE::Note(DE::kCut, ue_wrap::reflection::SlotIndexOf(actor), axleBefore, static_cast<int32_t>(Rig::AxleOffBrake(actor)), Rig::FastestBody(actor), Len(lin), before);
    return true;
}

void LogWire(const char* what, const AtvEntry& e, float dist,
             const FVector& wireLin, const FVector& cur, const FVector& wirePos) {
    UE_LOGI("[ATVC] %s dist=%.1f cur.z=%.1f wire.z=%.1f wireLin=(%.1f,%.1f,%.1f) |v|=%.1f "
            "stall=%d", what, dist, cur.Z, wirePos.Z,
            wireLin.X, wireLin.Y, wireLin.Z, Len(wireLin), e.stallPackets);
}

// A resting author's copy: its axle is put at its brake's angle where it stands, once a rest. A pose carries no axle angle, and a
// braked copy whose own is another than the author's rolls out of the band by itself, however often it is put back.
// `leave`: the cut drill's red, which marks it put and leaves it.
void SetAxle(AtvEntry& e, const FVector& at, const FRotator& rot, bool leave) {
    namespace DE = coop::atv_drill_events;
    const int32_t before = DE::On() ? static_cast<int32_t>(Rig::AxleOffBrake(e.actor)) : 0;
    e.axleSet = leave || Rig::TeleportRig(e.actor, at, rot, true);
    if (!e.axleSet) return;
    if (!leave) Rig::SetRigVelocity(e.actor, FVector{}, FVector{});
    if (DE::On()) DE::Note(DE::kAxle, ue_wrap::reflection::SlotIndexOf(e.actor), 1, before, 0.f, 0.f, 0.f, static_cast<int32_t>(Rig::AxleOffBrake(e.actor)));
}

// [dev] What the eject drill reads of the watched rig: each check of its parked mirror, kept for the last one.
const void* g_watched = nullptr;
dev::RestCheck g_restCheck;

void NoteRestCheck(const AtvEntry& e, float dist, const FVector& at, const FRotator& rot, bool placed, bool past) {
    if (!g_watched || e.actor != g_watched) return;
    ++g_restCheck.seq;
    if (placed) ++g_restCheck.places;
    g_restCheck.placed = placed;
    g_restCheck.pastEpisode = past;
    g_restCheck.spent = e.restReplaces >= kRestMaxReplaces;
    g_restCheck.distCm = dist;
    g_restCheck.at = at;
    g_restCheck.rot = rot;
}

}  // namespace

// The corrector, called only on packet arrival for an ATV this peer does not author; there is
// no per-frame mirror work. The body simulates between packets; its velocity is biased so it
// converges, and it is cut to the authority's pose when too far gone to converge gracefully.
// MTA's shape with one divergence: their pure-sync read writes the wire velocity hard every
// packet, as this does, and then nudges the transform by a per-frame slice of the position
// error; this biases velocity instead, because their vehicle is one rigid body and the ATV is
// a five-body constraint rig, where a per-frame root nudge stretches the suspension and axle
// bodies by the slice every frame, the very defect this model removes. Steering by velocity
// leaves the solver free to keep the rig rigid. Where braked wheels hold the rig against a
// velocity it is stepped instead, all its bodies together, so nothing is stretched.
void ApplyCorrection(AtvEntry& e, const coop::net::AtvStatePayload& p, bool snap) {
    // The control arm, resolved once: a config read per packet on a lane at 20 Hz per vehicle is
    // not free, and the value cannot change mid-session. Off, this function is the only thing that
    // stops: the rig still simulates, still receives vitals, still runs its own tick, so the two
    // arms are a single-variable comparison.
    static const bool sEnabled =
        ::coop::config::ResolveFlag(::coop::config_registry::rows::atv_corrector);
    if (!sEnabled) return;

    FVector cur; FRotator curRot;
    if (!A::GetRootTransform(e.actor, cur, curRot)) return;

    const FVector wirePos{ p.x, p.y, p.z };
    const FRotator wireRot{ p.pitch, p.yaw, p.roll };
    // Finite is not the same as sane: these go straight into PhysX. The dispatch rejects NaN and
    // Inf; this bounds the finite-but-absurd. Client-scoped by the standing rule: a symmetric
    // clamp would be the bug, since the host is authoritative about physics.
    const FVector wireLin = ClampVelocity({ p.linVelX, p.linVelY, p.linVelZ }, kMaxWireLinCmS);
    const FVector wireAng = ClampVelocity({ p.angVelX, p.angVelY, p.angVelZ }, kMaxWireAngDegS);

    const FVector err{ wirePos.X - cur.X, wirePos.Y - cur.Y, wirePos.Z - cur.Z };
    const float dist  = Len(err);
    const float warpD = kWarpBaseCm + kWarpPerSpeedS * Len(wireLin);
    const float dPitch = std::fabs(ue_wrap::NormalizeAxis(wireRot.Pitch - curRot.Pitch));
    const float dYaw   = std::fabs(ue_wrap::NormalizeAxis(wireRot.Yaw   - curRot.Yaw));
    const float dRoll  = std::fabs(ue_wrap::NormalizeAxis(wireRot.Roll  - curRot.Roll));

    // The two gates, computed once and read by every write site below.
    const bool linAtRest = Len(wireLin) <= kRestLinCmS;
    const bool angAtRest = Len(wireAng) <= kRestAngDegS;

    const uint64_t now = NowMs();
    const uint64_t rawDt = e.lastPktMs ? (now - e.lastPktMs) : kCorrMaxDtMs;
    const uint64_t dtMs = rawDt < kCorrMinDtMs ? kCorrMinDtMs
                                               : (rawDt > kCorrMaxDtMs ? kCorrMaxDtMs : rawDt);
    static const std::string sRed = coop::config::ResolveEnum(::coop::config_registry::rows::atv_cut_drill);
    static const bool slowNudge = sRed == "slow_nudge", crawlOff = sRed == "crawl_off", axleLoose = sRed == "axle_loose", axleRest = sRed == "axle_rest";   // [dev] the cut drill's reds
    const bool haveLast = e.lastPktMs != 0;
    e.lastPktMs = now;
    const FVector gone{ wirePos.X - e.restPos.X, wirePos.Y - e.restPos.Y, wirePos.Z - e.restPos.Z };
    const bool crawls = haveLast && linAtRest && Len(gone) > kCrawlAwayCm && !crawlOff;
    if (!haveLast || !linAtRest || crawls) e.restPos = wirePos;
    // The author's brake, off the block: the copy takes the bit only after this.
    const bool braked = (p.stateBits & coop::net::kAtvBrake) != 0 && !axleLoose;
    if (e.axleSet && (!linAtRest || !braked)) {
        e.axleSet = false;
        coop::atv_drill_events::Note(coop::atv_drill_events::kAxle, ue_wrap::reflection::SlotIndexOf(e.actor), 0, 0);
    }

    // Every test is inverted on purpose, MTA's own idiom: a comparison against NaN is false, so
    // written this way a NaN warps rather than feeding a corrective velocity computed from
    // garbage. The three angles are tested separately: folding them through a max first destroys
    // the property, since a nested-ternary max silently returns the finite operand.
    if (snap || !(dist <= warpD) ||
        !(dPitch <= kWarpAngleDeg) || !(dYaw <= kWarpAngleDeg) || !(dRoll <= kWarpAngleDeg)) {
        // Logged after the cut succeeds; an instrument reporting an action it did not take is worse than none.
        if (!Cut(e.actor, wirePos, wireRot, wireLin, wireAng, braked)) return;
        char what[64];
        std::snprintf(what, sizeof(what), "WARP off by pitch=%.0f yaw=%.0f roll=%.0f", dPitch, dYaw, dRoll);
        LogWire(what, e, dist, wireLin, cur, wirePos);
        ++g_warps;
        e.stepping = false;
        return;
    }

    // The author is parked: mirror its pose, never its velocity, then leave the rig alone. Falling
    // through would write a zero velocity onto a settled body every packet, the measured cause of
    // the fall.
    if (linAtRest && angAtRest && !crawls) {
        e.stallPackets = 0;
        e.stepping     = false;
        e.lastErrCm    = -1.f;
        if (braked && !e.axleSet) SetAxle(e, cur, curRot, axleRest);
        if (dist <= kCorrDeadbandCm) {  // in band and nobody moving it: touch nothing. The episode counter is not cleared here, since landing in band is the expected result of a re-place
            NoteRestCheck(e, dist, wirePos, wireRot, false, false);
            return;
        }
        const bool past = now - e.lastRestPlaceMs > kRestEpisodeMs;
        // [dev] atv_eject_after_red: a sagging copy starts a new episode like any other.
        static const std::string s_after = coop::config::ResolveEnum(::coop::config_registry::rows::atv_eject_after_red);
        static const bool s_limitRed = s_after == "limit" || s_after == "both";
        if (past && (e.restReplaces < kRestMaxReplaces || dist > kRestSagCm || s_limitRed)) e.restReplaces = 0;  // a new episode
        if (e.restReplaces >= kRestMaxReplaces) {   // already said our piece, below
            NoteRestCheck(e, dist, wirePos, wireRot, false, past);
            return;
        }
        ++e.restReplaces;
        e.lastRestPlaceMs = now;
        if (!Cut(e.actor, wirePos, wireRot, FVector{}, FVector{}, braked)) return;   // put down still, as its author stands
        ++g_restPlaces;
        NoteRestCheck(e, dist, wirePos, wireRot, true, past);
        if (e.restReplaces >= kRestMaxReplaces) {
            // The line names the class, not a subsystem, and points at the cheapest discriminator
            // first: ride height, the body's Z above the mean of its own rig bodies in the probe
            // line, separates a rig of the wrong shape (ours, always; the last case was our own
            // collision guard cancelling the wheel hit delegates and taking the rig's shape with
            // them) from a rig in the wrong place (possibly the world's). A pose lane can only ever
            // fix the second, and a verdict that points outward when the cause is ours sends the
            // next session to measure the world.
            UE_LOGW("atv: a parked mirror would not stay on the authority's pose after %d "
                    "re-places (last error %.1f cm). CHECK THE RIG'S SHAPE BEFORE THE WORLD: "
                    "compare rideH in [ATVP] on both peers ([dev] atv_probe=1). If they differ, "
                    "the mirror is DEFORMED and no pose correction can fix it -- last time that "
                    "was our own collision guard. Only if the shapes agree is this about the "
                    "world (terrain, or a hook coupling the rig to a prop the author cannot see)",
                    kRestMaxReplaces, dist);
        }
        return;
    }
    if (!linAtRest || crawls) {   // the episode ended because the author moved
        e.restReplaces = 0;
        if (g_watched && e.actor == g_watched) ++g_restCheck.moves;
    }

    // Is the correction working? Count packets where the error stayed outside the deadband and
    // refused to shrink; past the limit, cut instead of nudging.
    if (dist <= kCorrDeadbandCm) {
        e.stallPackets = 0;
    } else if (e.lastErrCm >= 0.f && dist >= e.lastErrCm * kStallShrinkFrac) {
        ++e.stallPackets;
    } else {
        e.stallPackets = 0;
    }
    e.lastErrCm = dist;
    if (dist <= kCorrDeadbandCm || dist > kStepReachCm) e.stepping = false;
    if (e.stallPackets >= kStallWarpPackets && dist <= kStepReachCm && !slowNudge) {
        e.stallPackets = 0;
        e.stepping = true;
    }
    if (e.stallPackets >= kStallWarpPackets) {
        e.stallPackets = 0;
        e.lastErrCm = -1.f;
        if (!Cut(e.actor, wirePos, wireRot, wireLin, wireAng, braked)) return;
        LogWire("CUT", e, dist, wireLin, cur, wirePos);
        ++g_stallWarps;
        UE_LOGI("atv: correction stalled at %.1f cm -- cut to the authority's pose "
                "(a nudge cannot move a body at rest)", dist);
        return;
    }

    const auto sample = [&](const char* what) {
        if (now - g_lastSampleLogMs < kSampleLogMs) return;
        g_lastSampleLogMs = now;
        LogWire(what, e, dist, wireLin, cur, wirePos);
    };
    // A parked author that only rocks is not slow: its mirror takes the angular component alone, below.
    const bool slow = (crawls || (!linAtRest && Len(wireLin) <= kSlowLinCmS)) && !slowNudge &&
                      (dist > kSlowBandCm || dPitch > kSlowTurnDeg || dYaw > kSlowTurnDeg || dRoll > kSlowTurnDeg);
    if (slow || e.stepping) {
        const float step = kSlowStepCm + (slow ? Len(wireLin) * static_cast<float>(dtMs) / 1000.f : 0.f);
        const float k = dist > step ? step / dist : 1.f;
        const auto toward = [](float from, float to) {
            return from + (std::max)(-kSlowTurnDeg, (std::min)(kSlowTurnDeg, ue_wrap::NormalizeAxis(to - from)));
        };
        const FVector at{ cur.X + err.X * k, cur.Y + err.Y * k, cur.Z + err.Z * k };
        const FRotator lie{ toward(curRot.Pitch, wireRot.Pitch), toward(curRot.Yaw, wireRot.Yaw), toward(curRot.Roll, wireRot.Roll) };
        if (Rig::TeleportRig(e.actor, at, lie)) {
            ++g_slowSteps;
            // At speed the wheels keep their spin and the root takes the author's velocity below.
            if (slow) {
                Rig::SetRigVelocity(e.actor, wireLin, wireAng);
                sample("STEP");
                return;
            }
        }
    }

    FVector lin = wireLin;
    // The corrective term is a linear push, so the linear gate governs it too: a parked-but-rocking
    // author reaches here, and pushing its resting mirror is the defect.
    if (dist > kCorrDeadbandCm && !linAtRest) {
        // Close kCorrGain of the error over the observed interval, not a fixed window (see the
        // constant).
        const float gain = kCorrGain * 1000.f / static_cast<float>(dtMs);
        FVector corr{ err.X * gain, err.Y * gain, err.Z * gain };
        const float mag = Len(corr);
        if (mag > kCorrMaxCmS) {
            const float k = kCorrMaxCmS / mag;
            corr.X *= k; corr.Y *= k; corr.Z *= k;
        }
        lin.X += corr.X; lin.Y += corr.Y; lin.Z += corr.Z;
    }
    // Rotation gets no corrective velocity: mapping a rotator delta onto an angular
    // velocity is only exact for small aligned deltas, and an ATV on the ground takes its
    // orientation from the terrain once its position and velocity agree. The step turns a slow
    // author's copy, and the angle warp arm catches the rest.
    sample(dist > kCorrDeadbandCm ? "NUDGE" : "INBAND");
    WriteMirrorVelocity(e.actor, lin, wireAng, linAtRest);
    ++g_corrs;
}

namespace dev {

void WatchRest(const void* actor) {
    g_watched = actor;
    g_restCheck = RestCheck{};
}

RestCheck LastRestCheck() { return g_restCheck; }

}  // namespace dev

Counters ReadCounters() {
    return Counters{ g_corrs, g_warps, g_stallWarps, g_restPlaces, g_slowSteps };
}

}  // namespace coop::atv_corrector
