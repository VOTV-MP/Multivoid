// coop/player/peer_ragdoll_follow.cpp -- a fallen peer's body following the sender's streamed pelvis (PeerRagdoll, second
// translation unit).
//
// The sender's plush pelvis (location, linear velocity) streams at the pose rate. Each packet the body's pelvis is pulled
// toward the streamed one in XY, and the body is left alone while the sender's plush rests, so a body that has settled
// sleeps. A body farther than the warp row from it is placed over it in X, Y and Z instead (pelvis onto pelvis: that body
// lies; a late join's rise places a STANDING Mesh by its feet, PlaceStandingOnStreamed, and a live rise only in XY).
// The torso's shape is held by the physics asset's hard anatomical joints, not by the stream.
//
// Divergence from MTA, one line: it corrects a ped by lerping its position toward the target (CClientPed.cpp:5403,
// m_interp.pos.vecError), which would pull the bodies through their joints; this writes the pelvis body's VELOCITY, so the
// constrained bodies follow it.

#include "coop/player/peer_ragdoll.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/peer_ragdoll_asset.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cmath>

namespace coop {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

namespace {

constexpr int kLoggedWrites = 3;  // the first writes and the first warps of a fall that are logged one by one
constexpr int kLoggedWakes = 10;  // the first wakes of a fall that are logged one by one
constexpr int kLoggedSkips = 10;  // the first packets of a fall that left the body alone, logged one by one
constexpr float kPlacedMoveCm = 1.f;  // the puppet's actor is placed again once the streamed pelvis moved this far

constexpr float kFeetAboveStreamedCm = 5.f;  // the rise stands the Mesh's feet this far above the streamed pelvis's height

// The ragdoll drill's red `ragdoll_drill_no_place`: the placement, at the rise and at a warp, is skipped.
bool PlaceDisabled() {
    static const bool s_noPlace = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_place);
    return s_noPlace;
}

// The ragdoll drill's red `ragdoll_drill_no_rest`: the rest hysteresis is bypassed, so the follow never sleeps at rest and pulls
// at every packet (the defect the hysteresis fixed: the follow kept writing velocity into a resting body).
bool NoRestRed() {
    static const bool s_noRest = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_rest);
    return s_noRest;
}

float Xy(float dx, float dy) { return std::sqrt(dx * dx + dy * dy); }

float Len3(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }

}  // namespace

bool PeerRagdoll::PlaceOverStreamed(void* mesh, const FVector& pelvis, const FVector& streamed) {
    if (PlaceDisabled()) return true;
    ue_wrap::FTransform xf;
    if (!E::ReadComponentWorldTransform(mesh, xf)) return false;
    return E::SetComponentWorldLocation(
        mesh, FVector{xf.TX + (streamed.X - pelvis.X), xf.TY + (streamed.Y - pelvis.Y), xf.TZ + (streamed.Z - pelvis.Z)});
}

// A late join's placement: the puppet stands, the sender's plush lies. The Mesh component (the skeleton's root, at the capsule's
// bottom) goes onto the streamed pelvis in XY and its feet to the plush's height, so the body starts above the floor the plush
// lies on and falls onto it; a pelvis-onto-pelvis move would sink the standing legs into the terrain.
bool PeerRagdoll::PlaceStandingOnStreamed(void* mesh, const FVector& pelvis, const FVector& streamed) {
    if (PlaceDisabled()) return true;
    ue_wrap::FTransform xf;
    if (!E::ReadComponentWorldTransform(mesh, xf)) return false;
    return E::SetComponentWorldLocation(
        mesh, FVector{xf.TX + (streamed.X - pelvis.X), xf.TY + (streamed.Y - pelvis.Y), streamed.Z + kFeetAboveStreamedCm});
}

// A live rise's placement, for a puppet that lags far behind the sender: the XY of the move onto the streamed pelvis, the
// Mesh's own height (the feet rule would start the body about a metre above the plush mid-fall).
bool PeerRagdoll::PlaceXyOnStreamed(void* mesh, const FVector& pelvis, const FVector& streamed) {
    if (PlaceDisabled()) return true;
    ue_wrap::FTransform xf;
    if (!E::ReadComponentWorldTransform(mesh, xf)) return false;
    return E::SetComponentWorldLocation(mesh, FVector{xf.TX + (streamed.X - pelvis.X), xf.TY + (streamed.Y - pelvis.Y), xf.TZ});
}

// Copied at each rise from the rows peer_ragdoll_asset holds, so a changed row applies from the next fall and a rise scans no ini.
void PeerRagdoll::ReadFollowTuning() {
    const coop::peer_ragdoll_asset::FollowRows& t = coop::peer_ragdoll_asset::FollowTuning();
    follow_.tauS = t.tauS;
    follow_.maxCms = t.maxCms;
    follow_.deadCm = t.deadCm;
    follow_.deadCms = t.deadCms;
    follow_.wakeCm = t.wakeCm;
    follow_.restCms = t.restCms;
    follow_.restMs = t.restMs;
    follow_.warpCm = t.warpCm;
    UE_LOGI("PeerRagdoll: follow tuning: tau %.0f ms, pull max %.0f cm/s, dead band %.0f cm and %.0f cm/s, wake %.0f cm, rest "
            "under %.0f cm/s for %llu ms, warp over %.0f cm", static_cast<double>(follow_.tauS * 1000.f),
            static_cast<double>(follow_.maxCms), static_cast<double>(follow_.deadCm), static_cast<double>(follow_.deadCms),
            static_cast<double>(follow_.wakeCm), static_cast<double>(follow_.restCms),
            static_cast<unsigned long long>(follow_.restMs), static_cast<double>(follow_.warpCm));
}

// The sender's plush is at rest when its streamed pelvis speed has stayed under restCms for restMs.
void PeerRagdoll::NoteRest(float streamedSpeed, uint64_t nowMs) {
    if (streamedSpeed >= follow_.restCms) {
        follow_.restSinceMs = 0;
        follow_.atRest = false;
        return;
    }
    if (follow_.restSinceMs == 0) follow_.restSinceMs = nowMs;
    follow_.atRest = nowMs - follow_.restSinceMs >= follow_.restMs;
}

// A write reached the body at this packet. A write after a packet that wrote nothing opens a wake: the follow's rest, then its
// work again. The drill judges the wakes and the written time over the seconds the sender lies at rest.
void PeerRagdoll::NoteWrite(bool wasWriting, uint64_t nowMs, float err, float speed) {
    if (!wasWriting) {
        ++follow_.wakes;
        if (follow_.wakes <= kLoggedWakes)
            UE_LOGI("PeerRagdoll: follow wake %d at packet %d: err_xy %.0f cm, streamed speed %.0f cm/s, rest latch closed=%d, "
                    "awake=%d", follow_.wakes, follow_.packets, static_cast<double>(err), static_cast<double>(speed),
                    follow_.atRest ? 1 : 0, follow_.pelvisAwake ? 1 : 0);
    }
    follow_.writing = true;
    follow_.lastWriteMs = nowMs;
}

// A packet that left the body alone, said for the first kLoggedSkips of a fall: `why` names the branch, `err` and `speed` are
// what it read, so a wake that follows can be told from a resting body being pushed.
void PeerRagdoll::NoteSkip(const char* why, float err, float speed) {
    if (++follow_.skips > kLoggedSkips) return;
    UE_LOGI("PeerRagdoll: follow skip %d at packet %d (%s): err_xy %.0f cm, streamed speed %.0f cm/s, rest latch closed=%d",
            follow_.skips, follow_.packets, why, static_cast<double>(err), static_cast<double>(speed), follow_.atRest ? 1 : 0);
}

void PeerRagdoll::FollowPelvis(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor) {
    void* const mesh = rise_.mesh.Get();
    if (!mesh) return;
    const FVector streamed{snap.x, snap.y, snap.z};
    const FVector streamedVel{snap.linVelX, snap.linVelY, snap.linVelZ};
    ++follow_.packets;
    follow_.asleep = false;
    // The write of the packet before drove the body until this one: that gap is written time. A packet that writes nothing ends
    // the run; the next write opens a wake.
    const uint64_t nowMs = NowMs();
    if (follow_.writing && follow_.prevPacketMs != 0) follow_.writeMs += nowMs - follow_.prevPacketMs;
    follow_.prevPacketMs = nowMs;
    const bool wasWriting = follow_.writing;
    follow_.writing = false;

    FVector pelvis{};
    if (!E::GetBoneWorldLocation(mesh, rise_.pelvisBone, pelvis)) return;
    const float ex = streamed.X - pelvis.X, ey = streamed.Y - pelvis.Y;
    const float err = Xy(ex, ey);
    follow_.errLast = err;
    if (err > follow_.errMax) follow_.errMax = err;

    const float speed = Len3(streamedVel);
    NoteRest(speed, nowMs);
    if (follow_.atRest) ++follow_.restPackets;
    // The puppet's actor is the player's place for everything that reads it (the nameplate, the hit judge): it goes to the
    // streamed pelvis, no sweep, rotation kept. The Mesh is detached from it, so this moves nothing of the body. A pelvis
    // that moved under a centimetre since the last placement leaves it where it is.
    if (!follow_.havePlaced || Len3(FVector{streamed.X - follow_.lastPlaced.X, streamed.Y - follow_.lastPlaced.Y,
                                           streamed.Z - follow_.lastPlaced.Z}) >= kPlacedMoveCm) {
        E::SetActorLocation(puppetActor, streamed);
        follow_.lastPlaced = streamed;
        follow_.havePlaced = true;
    }

    // MTA places a ped farther from its target than its threshold instead of interpolating it (CClientPed.cpp:5477).
    const bool warpDue = follow_.warpCm > 0.f && err > follow_.warpCm;
    if (warpDue) {
        const bool placed = PlaceOverStreamed(mesh, pelvis, streamed) &&
                            E::WriteBodyLinearVelocity(mesh, rise_.pelvisBone, streamedVel);
        if (!placed) {
            ++follow_.failedWrites;
            return;
        }
        ++follow_.warps;
        NoteWrite(wasWriting, nowMs, err, speed);
        if (follow_.warps <= kLoggedWrites)
            UE_LOGI("PeerRagdoll: follow warp %d at packet %d: err_xy %.0f cm over the %.0f cm threshold -> the Mesh placed over "
                    "the streamed pelvis (%.0f,%.0f,%.0f), pelvis velocity set to the streamed (%.0f,%.0f,%.0f)", follow_.warps,
                    follow_.packets, static_cast<double>(err), static_cast<double>(follow_.warpCm),
                    static_cast<double>(streamed.X), static_cast<double>(streamed.Y), static_cast<double>(streamed.Z),
                    static_cast<double>(streamedVel.X), static_cast<double>(streamedVel.Y), static_cast<double>(streamedVel.Z));
        return;
    }

    if (follow_.atRest) {
        // A body whose plush rests is left alone until it is wakeCm away; a write that began then runs until the error is
        // back under the dead band.
        if (NoRestRed()) follow_.pelvisAwake = true;
        else if (follow_.pelvisAwake && err <= follow_.deadCm) follow_.pelvisAwake = false;
        else if (!follow_.pelvisAwake && err > follow_.wakeCm) follow_.pelvisAwake = true;
        if (!follow_.pelvisAwake) {
            follow_.asleep = true;
            NoteSkip("at rest, inside the wake distance", err, speed);
            return;
        }
    } else {
        follow_.pelvisAwake = false;
        if (speed <= follow_.deadCms && err <= follow_.deadCm) {  // a resting body inside the dead band gets no write
            NoteSkip("rest latch not closed, inside the dead band", err, speed);
            return;
        }
    }

    // The pull term's vector norm is clamped, not each axis.
    float px = ex / follow_.tauS, py = ey / follow_.tauS;
    const float pull = Xy(px, py);
    if (pull > follow_.maxCms) {
        const float k = follow_.maxCms / pull;
        px *= k;
        py *= k;
    }
    // Height is left to gravity: the plush and this body lie at different heights, so the write keeps the body's own vz.
    // The ragdoll drill's red `ragdoll_drill_no_pull`: the pull's velocity write is skipped.
    static const bool s_noPull = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_pull);
    if (s_noPull) return;
    FVector own{};
    if (!E::ReadBodyLinearVelocity(mesh, rise_.pelvisBone, own)) {
        ++follow_.failedWrites;
        return;
    }
    const FVector v{streamedVel.X + px, streamedVel.Y + py, own.Z};
    if (!E::WriteBodyLinearVelocity(mesh, rise_.pelvisBone, v)) {
        ++follow_.failedWrites;
        return;
    }
    ++follow_.writes;
    NoteWrite(wasWriting, nowMs, err, speed);
    if (follow_.atRest) ++follow_.restWrites;
    if (follow_.writes <= kLoggedWrites)
        UE_LOGI("PeerRagdoll: follow write %d at packet %d: err_xy %.0f cm, streamed speed %.0f cm/s -> pelvis body velocity "
                "(%.0f,%.0f,%.0f) (own vz %.0f)", follow_.writes, follow_.packets, static_cast<double>(err),
                static_cast<double>(speed), static_cast<double>(v.X), static_cast<double>(v.Y), static_cast<double>(v.Z),
                static_cast<double>(own.Z));
}

// The end's one line: where the body lies against the sender's last streamed pelvis, and what the packets did.
void PeerRagdoll::SayFollowEnd() {
    void* const mesh = rise_.mesh.Get();
    FVector pelvis{};
    const bool read = mesh && E::GetBoneWorldLocation(mesh, rise_.pelvisBone, pelvis);
    if (!read || !follow_.haveStreamed) {
        UE_LOGI("PeerRagdoll: follow END: %d pelvis packets, %d writes (%d failed), %d warps, %d rest packets, %d rest writes, %d "
                "wakes, %llu ms written; %s", follow_.packets, follow_.writes, follow_.failedWrites, follow_.warps, follow_.restPackets,
                follow_.restWrites, follow_.wakes, static_cast<unsigned long long>(follow_.writeMs), read ? "no pelvis was streamed" : "the body's pelvis did not read");
        return;
    }
    const float d = Xy(pelvis.X - follow_.streamed.X, pelvis.Y - follow_.streamed.Y);
    UE_LOGI("PeerRagdoll: follow END: body pelvis (%.0f,%.0f,%.0f), streamed pelvis (%.0f,%.0f,%.0f), d_xy=%.0f cm; %d pelvis "
            "packets, %d writes (%d failed), %d warps, %d rest packets, %d rest writes, %d wakes, %llu ms written, at rest=%d; XY "
            "error at a packet: last %.0f cm, largest %.0f cm",
            static_cast<double>(pelvis.X), static_cast<double>(pelvis.Y), static_cast<double>(pelvis.Z),
            static_cast<double>(follow_.streamed.X), static_cast<double>(follow_.streamed.Y),
            static_cast<double>(follow_.streamed.Z), static_cast<double>(d), follow_.packets, follow_.writes,
            follow_.failedWrites, follow_.warps, follow_.restPackets, follow_.restWrites, follow_.wakes,
            static_cast<unsigned long long>(follow_.writeMs), follow_.atRest ? 1 : 0, static_cast<double>(follow_.errLast), static_cast<double>(follow_.errMax));
}

}  // namespace coop
