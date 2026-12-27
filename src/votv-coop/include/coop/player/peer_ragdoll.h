// coop/player/peer_ragdoll.h -- how a viewer shows a fallen peer (wire kStateBitRagdoll). Gameplay layer (principle 7):
// engine access via ue_wrap only. Game thread only. Owned by RemotePlayer, which keys its glue off the return values.
//
// Two displays, chosen ONCE at the bit's rising edge from the host's row world.ragdoll_plush and held to the fall's end:
//   BODY (the default): the puppet's own `Mesh` simulates on the game's kerfurOmegaV1_Physics (peer_ragdoll_asset), detached
//     from the capsule, its child `mesh_playerVisible` hidden, typed PhysicsBody and ignoring Pawn as the plush does (it pushes
//     nobody; the capsule, still colliding, is the push a viewer feels), pulled toward the streamed pelvis (peer_ragdoll_follow).
//   PLUSH: VOTV's own playerRagdoll_C spawned visible at the streamed pelvis, the puppet pelvis-attached to it and its own
//     meshes hidden; its pelvis is slaved to the streamed linear and angular velocity. The single-player look.
// Neither is shown in place of the other: a body that cannot rise leaves the puppet standing, never a plush.
//
// A body rise is placed by its cause: a LATE JOIN (no standing pose ever read for the puppet) stands the Mesh's feet above the
// streamed pelvis; a LIVE rise keeps the Mesh's height, moving it in XY only when the puppet lags far behind the sender.
// The edge ARMS the rise and the first pose packet after it COMPLETES it (the display needs the streamed pelvis). Active() is
// true from the edge to the end except after a failed rise, so the flag readers see a downed peer as the wire does.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <array>
#include <cstdint>

namespace coop {

class PeerRagdoll {
public:
    // Wire-bit edge detector, called on every pose packet with the streamed kStateBitRagdoll. The rising edge captures the
    // style and arms the rise; the falling edge ends the display, exactly once per transition (a dropped edge self-heals on
    // the next packet; TeardownForDestroy resets the latch so a recycled puppet re-converges). A rise still pending 2 s
    // after its edge is given up here, said once, and the puppet stands. Returns true when an END ran or a pending rise gave up
    // this call: the owner re-bases its presentation yaw on the wire truth and tells the seat owner (a seat change swallowed
    // while the display was pending is applied then). The rising edge is announced for the peer's `slot`
    // (puppet_events::AnnounceFall); a display of no peer passes a slot of none.
    bool OnWireBit(bool ragdollBit, void* puppetActor, ue_wrap::reflection::SlotId puppetIdx, uint8_t slot);

    // The ragdoll pose stream (RemotePlayer::SetRagdollPose), once per fresh packet. The first one after the edge completes
    // the rise; later ones drive the display (plush: the pelvis velocity; body: the follow). `slot` is the peer's slot, for
    // the seat owner a body rise lets go of the puppet through (puppet_seat::ReleaseForFall).
    enum class PoseResult {
        NotShown,  // no live display took the packet
        Shown,     // it reached a live display, which keeps the owner's ApplyToEngine running
        GaveUp     // the rise failed or timed out this call, at any step (the puppet stands): the owner tells the seat owner
                   // (OnBodyChanged), which seats the puppet again after a body's release and applies a swallowed seat change
    };
    PoseResult SetPose(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, ue_wrap::reflection::SlotId puppetIdx,
                       uint8_t slot);

    // ApplyToEngine head. While a display is shown the owner pose-drives nothing: the plush's attachment owns the puppet's
    // transform, and under a body the follow places the puppet's actor.
    enum class Drive {
        Inactive,   // not shown (idle, rise pending, or failed): the owner pose-drives as normal
        Attached,   // a display is shown and owns the transform this tick: the owner returns
        StoppedNow  // the display died under us (a level transition's GC) or the pending rise timed out: undone, the owner re-bases,
                    // tells the seat owner and pose-drives now
    };
    Drive DriveAttached(void* puppetActor, ue_wrap::reflection::SlotId puppetIdx);

    // RemotePlayer::Destroy and Spawn teardown (a world change leaves a puppet with no Destroy): the plush actor dies (it would orphan otherwise); a body's `Mesh` dies with the puppet
    // actor, so nothing is restored. Every latch resets so a recycled puppet re-converges.
    void TeardownForDestroy();

    // A skin change while a body is shown (mid-activity, principle 8) needs nothing here: measured, the engine itself keeps every
    // physics body of the Mesh simulating through SetSkeletalMesh, and the physics asset is patched in place, so the rebuilt
    // bodies take the patched constraints. The drill's skin arm guards that, with no product code behind it.
    // A skin change while a PLUSH is shown rebuilds the skin rig visible: the owner calls this after the change, and the rig is
    // hidden again.
    void OnSkinChanged(void* puppetActor);

    // From the edge while the rise is pending or shown; false after a failed rise and after the end.
    bool Active() const { return phase_ == Phase::Pending || phase_ == Phase::Shown; }

    // The simulating skeletal mesh that renders the fallen peer: the puppet's `Mesh` (body) or the plush's mesh (plush); null
    // until the rise is shown and after the end.
    void* FlopComponent() const;

    // The puppet's `Mesh` while a BODY is shown, else null.
    void* OwnMesh() const;

    // The plush actor while a PLUSH display is shown, else null.
    void* PlushActor() const { return (phase_ == Phase::Shown && style_ == Style::Plush) ? plush_.Get() : nullptr; }

    // The newest pelvis the sender streamed during this fall, either style: where, how fast, and (body only) whether the
    // follow reads it at rest and whether the follow left the body alone at that packet (it wrote nothing: at rest and inside
    // its wake distance). `have` is false before the fall's first packet. `lastWriteMs` is the steady-clock time of the
    // follow's newest write to the body (a pull or a warp), 0 before the first. `wakes` counts the runs of writes that began
    // after a packet that wrote nothing, and `writeMs` the time the follow's writes drove the body (each packet that follows a
    // write adds the gap since the packet before it), both over the fall. `atRest` is the follow's own rest latch (the streamed
    // speed under the rest row for its time), closed. The ragdoll drill's reads: it judges the follow by the growth of the
    // wakes and the written time from the moment that latch closes.
    struct Streamed {
        ue_wrap::FVector pelvis{}, linVel{};
        bool have = false, atRest = false, followAsleep = false;
        uint64_t lastWriteMs = 0;
        int wakes = 0;
        uint64_t writeMs = 0;
    };
    Streamed LastStreamed() const {
        return {follow_.streamed, follow_.streamedVel, follow_.haveStreamed, follow_.atRest,
                follow_.asleep,   follow_.lastWriteMs, follow_.wakes,        follow_.writeMs};
    }

    // The follow's one-line account (where the body lies against the last streamed pelvis, what the packets did). The end says
    // it before the restore; the drill says it before a verdict that ends its run while the fall is still shown.
    void SayFollowEnd();

    // While a BODY is shown: where the Mesh's pelvis lay against the streamed pelvis right after the rise's placement (read before
    // the follow or the physics moved it), in cm: xyCm the distance in XY (negative when no body is shown) and aboveCm its height
    // minus the streamed one's (positive: the body starts above the sender's plush; kHeightUnread when no body is shown). The
    // ragdoll drill's rise checks: that the body was placed, and that a live rise did not start it in the air.
    static constexpr float kHeightUnread = -1.0e9f;
    struct RisePlacement {
        float xyCm = -1.f, aboveCm = kHeightUnread;
    };
    RisePlacement RisePlaced() const {
        return (phase_ == Phase::Shown && style_ == Style::Body) ? RisePlacement{rise_.placedXyCm, rise_.placedAboveCm} : RisePlacement{};
    }

    // True if `actor` is the displayed body: the `Mesh` (body) or the live plush actor (plush).
    bool OwnsBody(void* actor) const;

private:
    enum class Style : uint8_t { Body, Plush };
    enum class Phase : uint8_t { Idle, Pending, Shown, Failed };

    static constexpr int kChannels = 32;  // ECollisionChannel values a body rise saves and restores

    // What a body rise saved and which of its steps RAN: the end and the undo reverse the steps that ran. A flag is set before
    // its step's calls, so the undo never depends on a call's result: a call that changed something and still said false is
    // reversed too.
    struct BodyRise {
        ue_wrap::CachedObjRef mesh, child, parent, savedAsset;
        ue_wrap::reflection::FName pelvisBone{};  // interned once at the rise, for the follow's per-packet reads and writes
        int savedCollision = -1;
        int savedObjectType = -1;  // the Mesh's ECollisionChannel before the fall; the fall sets PhysicsBody, the undo writes this back
        ue_wrap::CachedObjRef capsule;  // the puppet's capsule, held only by the drill's red ragdoll_drill_capsule_aside
        int savedCapsuleCollision = -1;
        std::array<int8_t, kChannels> savedResp{};
        ue_wrap::FVector relLoc{};
        ue_wrap::FRotator relRot{};
        float placedXyCm = -1.f;  // the pelvis's XY distance from the streamed one, read right after the placement
        float placedAboveCm = kHeightUnread;  // the pelvis's Z minus the streamed one's, read at the same moment
        bool placed = false, assetSet = false, collisionSet = false, respSet = false, capsuleAside = false, detached = false,
             objTypeSet = false, childHidden = false, simulating = false;
    };

    // The body's follow: its tuning (read from the rows at each rise), the rest state the streamed pelvis speed decides, and
    // the counts the end line says.
    struct Follow {
        float tauS = 0.25f, maxCms = 300.f, deadCm = 20.f, deadCms = 5.f, wakeCm = 40.f, restCms = 5.f, warpCm = 300.f;
        uint64_t restMs = 500;
        uint64_t restSinceMs = 0;  // when the current streak under restCms began (0: not in one)
        bool atRest = false, pelvisAwake = false;
        bool asleep = false;  // the newest packet reached the follow at rest and it left the body alone
        uint64_t lastWriteMs = 0;  // when the follow last wrote the body (a pull or a warp)
        bool writing = false;      // the newest packet wrote the body
        uint64_t prevPacketMs = 0;  // when the packet before the newest arrived
        int wakes = 0;             // runs of writes that began after a packet that wrote nothing
        uint64_t writeMs = 0;      // the time the writes drove the body: each packet after a write adds the gap since the packet before
        ue_wrap::FVector streamed{}, streamedVel{};
        bool haveStreamed = false;
        ue_wrap::FVector lastPlaced{};  // the streamed pelvis the puppet's actor was last placed at
        bool havePlaced = false;
        int packets = 0, writes = 0, failedWrites = 0, warps = 0, skips = 0;
        int restPackets = 0, restWrites = 0;  // packets that found the sender at rest, the pull writes among them
        float errLast = 0.f, errMax = 0.f;  // body pelvis to streamed pelvis in XY at a packet, cm
    };

    static uint64_t NowMs();

    // peer_ragdoll.cpp: the plush display, the rise and end dispatch, the body's steps.
    void RisePlush(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, ue_wrap::reflection::SlotId puppetIdx);
    void RiseBody(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, uint8_t slot);
    bool RunBodySteps(void* mesh, void* puppetActor);
    void UndoBody(const char* why);
    void EndPlush(void* puppetActor, ue_wrap::reflection::SlotId puppetIdx);
    void EndBody();
    // The give-up is said at Info when a world change took the Mesh (expected), at Error otherwise.
    void GiveUp(const char* why);
    // True when it gave up a rise that waited too long this call: the three entry points answer it to the owner.
    bool CheckPendingTimeout();

    // peer_ragdoll_follow.cpp: the body's per-packet pull and the rest hysteresis.
    // The Mesh of a body that lies moved so its pelvis lies on `streamed` in X, Y and Z, rotation kept; `pelvis` is where it
    // lies now (the follow's warp).
    bool PlaceOverStreamed(void* mesh, const ue_wrap::FVector& pelvis, const ue_wrap::FVector& streamed);
    // A late join's placement of the STANDING Mesh: onto `streamed` in XY, its feet 5 cm above the streamed pelvis's height.
    bool PlaceStandingOnStreamed(void* mesh, const ue_wrap::FVector& pelvis, const ue_wrap::FVector& streamed);
    // A live rise's placement, for a puppet far behind the sender: onto `streamed` in XY, its height kept.
    bool PlaceXyOnStreamed(void* mesh, const ue_wrap::FVector& pelvis, const ue_wrap::FVector& streamed);
    void ReadFollowTuning();
    void FollowPelvis(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor);
    void NoteRest(float streamedSpeed, uint64_t nowMs);
    // A write reached the body at this packet: it opens a wake when the packet before wrote nothing. `err` and `speed` are what
    // the packet read, said with the first wakes of a fall.
    void NoteWrite(bool wasWriting, uint64_t nowMs, float err, float speed);
    // A packet that left the body alone, said (with what it read) for the first few of a fall.
    void NoteSkip(const char* why, float err, float speed);

    Style style_ = Style::Body;
    Phase phase_ = Phase::Idle;
    // Last WIRE-bit value acted on (edge detector: the rise and the end fire once per transition, no retry).
    bool wireState_ = false;
    // Whether this display ever read a pose with the ragdoll bit at 0 for this puppet: the rise that follows such a pose is LIVE
    // (the puppet stood where the sender stood a moment ago); a rise whose first pose already carries the bit is a LATE JOIN.
    // Reset only with the puppet (TeardownForDestroy).
    bool seenStanding_ = false;
    uint64_t pendingSinceMs_ = 0;

    // Plush: the spawned playerRagdoll_C; empty otherwise.
    ue_wrap::CachedObjRef plush_;

    BodyRise rise_;
    Follow follow_;
};

}  // namespace coop
