// coop/props/remote_prop.cpp -- the PropPose tick (one kinematic drive per peer slot), OnRelease,
// ForceRelease and the per-slot disconnect. The receivers live beside it: PropSpawn in
// remote_prop_spawn.cpp, PropDestroy in remote_prop_destroy.cpp, PropConvert in
// remote_prop_convert.cpp; the physics calls are ue_wrap/engine/engine_physics.

#include "coop/props/remote_prop.h"
#include "remote_prop_internal.h"  // impl-private (src-local), NOT under include/
#include "remote_prop_drive.h"     // g_drives, g_holds, the hold gate, ResolveAndStartDrive

#include "coop/config/config.h"           // ResolveEnum, for the hostile drill's red
#include "coop/config/config_registry.h"  // the hostile drill row
#include "coop/building/roll_bound.h"   // OnBound: a guest's dropped roll waits for its id before the lay is asked
#include "coop/dev/swinger_drill.h"     // NotePropPose, NotePropUnresolved
#include "coop/dev/two_hands_drill.h"   // NotePropPose
#include "coop/interactables/atv_drill_events.h"    // NoteMirrorBound: the ATV drill's arrival event
#include "coop/interactables/physmods_ask.h"        // OnBound: a module let go at a slot is asked at its bind
#include "coop/interactables/swinger_join_pose.h"   // Forget: a release supersedes a parked connect pose
#include "coop/props/active_drive.h"   // the delayed snapshot interp, shared with the trash carry stream
#include "coop/props/prop_hold_claim.h"  // OnSlotLeft: the leaver's wait line is forgotten with its hold gate
#include "coop/props/prop_sound.h"
#include "coop/props/trash_mirror.h"   // Retire (a trash mirror retires whole, pin released after the destroy)
#include "coop/element/bind_wait.h"  // OnBound / MarkDeferred: the bind funnel releases and marks
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors
#include "coop/element/prop.h"
#include "coop/element/quiescence_drain.h"  // SupersedePosCorrection: the release pose is the newest
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/chair_seat.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_act_host.h"  // overlap::OnBound: an overlap put waits for a prop's bind
#include "coop/props/pile_look.h"
#include "coop/creatures/family_prop.h"  // Bound: a creature on the prop lanes gets its copy's set-up at its bind
#include "coop/creatures/kerfur_held.h"  // OnPropBound: a kerfur copy waits for the prop it holds
#include "coop/creatures/walker_state_client.h"  // OnBound: a walker copy bound after the host sent its state takes the state here
#include "coop/props/prop_act_state.h"  // Retry: a state family copy bound after the host sent its state
#include "coop/props/roomba_sync.h"  // OnBound: a cleaner copy bound after the host sent its state takes the state here
#include "coop/props/miner_sync.h"  // OnBound: a mining rig copy bound after the host sent its state takes the state here
#include "coop/props/bucket_sync.h"  // OnBound: a late-bound bucket or bag copy takes its row; OnSlotLeft: a leaver's pour balances go
#include "coop/props/dingus_sync.h"  // OnBound: a dingus copy bound under a found key is marked found
#include "coop/world/bury/bury_client.h"  // OnPropBound: a grab mound waits for its prop's copy
#include "coop/props/prop_drive_host.h"    // OverrideClientSyncer: a release that writes the copy ends a client's row on it
#include "coop/props/prop_drive_stream.h"  // IsParked: the host's channel owns a parked copy
#include "coop/props/prop_syncer_host.h"   // ElectSyncer: a thrown prop is its thrower's to sync
#include "coop/props/prop_child_release.h"  // Defer: a jointed door waits for its parent
#include "coop/props/prop_park.h"  // Park / Unpark: a held prop, and a Character welded on it
#include "coop/props/prop_echo_suppress.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_stick_sync.h"  // the stuck wall-attachable gates
#include "coop/props/prop_wire_parity.h"  // ConvergeFrozenSleep, the release's flags
#include "coop/props/unresolved_pose_ledger.h"  // a pose-before-spawn race vs a sustained identity gap
#include "coop/props/bracket_position_wait.h"  // KeepIfWaiting: a release for a key whose spawn waits
#include "coop/element/identity_create.h"  // CreateOrAdoptPropMirror, the prop-mirror bind
#include "coop/props/trash_channel.h"  // the per-eid sync-time context; stale carry and release drops
#include "coop/interactables/drive_payload_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/swinger.h"
#include "ue_wrap/core/reflection.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::remote_prop {

namespace {

namespace R = ue_wrap::reflection;

// What this peer received of throws, for the throw arms: releases that carried a throw sequence, and the swings played.
uint32_t g_throwReleases = 0, g_whooshes = 0;
uint32_t g_releaseLaunches = 0;   // throw releases whose velocity was applied to a simulating copy
float    g_lastReleaseLaunch = 0.f;
ReleaseListener g_releaseListener = nullptr;   // [dev] a drill's, told at a client's release on the host
namespace E = ue_wrap::engine;

// ActiveDrive, BeginLerpToPose, AdvanceLerp, ResetDriveState, NowMs and the lerp
// constants come from coop/props/active_drive.h; the drive cache, the hold gate and the drive
// start live in remote_prop_drive.cpp.
using namespace coop::active_drive;

// [dev] held_step_off, the red of tick_probe_held: an ordinary held prop snaps to each pose.
bool HeldStepOff_() {
    static const bool s_off = [] {
        const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::held_step_off);
        if (off) UE_LOGW("remote_prop: RED ARM held_step_off -- an ordinary held prop snaps to each pose");
        return off;
    }();
    return s_off;
}

// [dev] two_hands_red=put_back, the two-hands drill's red: a door two drives write is put back, by the hand at rest too.
bool TwoHandsRed_() {
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::two_hands_red) == "put_back";
    static bool s_said = false;
    if (s_red && !s_said) { s_said = true; UE_LOGW("remote_prop: RED ARM two_hands_red=put_back"); }
    return s_red;
}

// What the tick asks before it shows a copy: a pose is held, the copy lives and the game is not moving it by physics. A
// mesh that simulates is the tick's to re-latch, or is dragged by this peer's own player.
bool CopyMayBeWritten(const ActiveDrive& drive) {
    if (!drive.ring.count || !drive.LiveActor()) return false;
    return !(drive.mesh && ue_wrap::engine::IsComponentSimulatingPhysics(drive.mesh));
}

// The frame step's question: a pose is still ahead of the copy. At rest nothing is asked of the engine; a copy the game
// moved at rest is the tick's.
bool SlideMayWrite(const ActiveDrive& drive) {
    return LerpInFlight(drive) && CopyMayBeWritten(drive);
}

// The owners a copy can have besides the drive of `slot`: another slot's drive or the host's driven-prop channel
// parking it, and a player's own grab on this peer.
bool DrivenElsewhere(void* actor, int slot) {
    return actor && (IsActorDrivenByOtherThan(actor, slot) || coop::prop_drive_stream::IsParked(actor));
}
bool GrabbedBy(void* player, void* actor) {
    return actor && player && ue_wrap::engine::IsMainPlayerGrabbing(player, actor);
}

// How a drive that ends with no release of its own gives its copy back, at a switch, the session's end and a leaver: a
// copy driven elsewhere is not touched, as at a release; one in this player's hand gets its physics back and is not
// written; any other lets go from the newest pose.
void GiveBackAtEnd(ActiveDrive& drive, void* actor, int slot, bool simulate) {
    if (DrivenElsewhere(actor, slot)) return;
    if (simulate && !GrabbedBy(coop::players::Registry::Get().Local(), actor)) SettleAtNewest(drive);
    coop::prop_park::Unpark(actor, drive.mesh, simulate);
}

// The held body of a live drive outlives its holder's session: a prop (its mesh is known), or a printed object, which is no
// prop_C and has none. A clump mirror does not.
bool StaysWhenHolderLeaves(const ActiveDrive& drive) {
    if (drive.mesh) return true;
    static const bool s_consume = coop::config::ResolveFlag(coop::config_registry::rows::prn_leave_consumes);
    return !s_consume && ue_wrap::printed_model::IsObject(drive.actor);
}

}  // namespace

void Tick(coop::net::Session& session) {
    // Every game-thread tick, from net_pump::Tick.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::Tick)");
    FlushDestroyRefusals();
    if (!session.connected()) {
        ForceRelease();
        return;
    }
    // The host reads slots 1..kMaxPeers-1 (its own held prop is published by local_streams, never
    // read back). A client reads every slot but its own: the host's pose arrives stamped slot 0 and
    // the relay stamps a forwarded peer pose with its origin slot (session_relay.cpp).
    const bool isHost = (session.role() == coop::net::Role::Host);
    const int firstSlot = isHost ? 1 : 0;
    const int lastSlot  = static_cast<int>(coop::players::kMaxPeers);
    const uint8_t localSlot = coop::players::Registry::Get().LocalPeerId();
    const uint64_t nowMs = NowMs();
    for (int slot = firstSlot; slot < lastSlot; ++slot) {
        if (!isHost && static_cast<uint8_t>(slot) == localSlot) continue;
        ActiveDrive& drive = g_drives[slot];
        coop::net::PropPoseSnapshot pose{};
        bool isNew = false;
        const bool have = session.TryGetRemotePropPose(slot, pose, &isNew);
        HoldGate& hold = g_holds[slot];
        if (have && isNew && IsHoldClosed(hold, pose.holdGen)) {
            // Poses the holder sent before its release or stick, arriving after it: the ended hold
            // starts nothing. Said once per hold.
            if (hold.tailSaidGen != pose.holdGen) {
                hold.tailSaidGen = pose.holdGen;
                UE_LOGI("remote_prop: slot %d pose of hold %u after that hold closed -- dropped", slot,
                        static_cast<unsigned>(pose.holdGen));
            }
        } else if (have && isNew) {
            // The stream is newest-wins by sequence, so every hold before this pose's is over: the
            // closed floor follows the live one and can never fall half the counter behind it,
            // where a newer hold would read as closed.
            if (pose.holdGen != 0) CloseHold(slot, static_cast<uint16_t>(pose.holdGen - 1));
            // A first snapshot, a changed identity (key or eid) or a new hold resolves and switches
            // physics off. The eid check catches a re-grab of a new clump whose key is still None; the
            // generation, a re-grab of the same prop before the last hold's release has arrived.
            const bool sameProp = drive.actor && KeyMatchesCache(slot, pose.key) && drive.lastEid == pose.elementId;
            const bool newHold = drive.actor && pose.holdGen != hold.driveGen;
            if (!sameProp || newHold) {
                if (drive.actor && !sameProp) {
                    // The peer switched props without a Release: the prior body goes back to
                    // physics unless a stick froze it mid-hold.
                    UE_LOGI("remote_prop: slot %d implicit release (peer switched to a new key/eid)", slot);
                    void* liveA = drive.LiveActor();
                    const bool back = !StickHoldsPhysicsOff(liveA) && !HostAuthorsTrashBody(liveA);
                    GiveBackAtEnd(drive, liveA, slot, back);
                } else if (drive.actor) {
                    UE_LOGI("remote_prop: slot %d hold %u takes the prop of hold %u before that hold's release",
                            slot, static_cast<unsigned>(pose.holdGen), static_cast<unsigned>(hold.driveGen));
                }
                // A switch to another prop is the hand letting this one go; a new hold of the same prop is not.
                if (drive.actor) EndSlotDrive(slot, /*released=*/!sameProp);
                ResolveAndStartDrive(slot, pose);
            }
            if (drive.actor && LocalDragsDoor(drive.LiveActor(), slot, pose.holdGen)) {   // a drag began mid-stream
                coop::prop_park::Unpark(drive.LiveActor(), drive.mesh, /*rootSimulates=*/true);
                EndSlotDrive(slot, /*released=*/false);   // the local drag took it; the hand has not let go
            }
            if (drive.LiveActor()) {
                // The pose joins the drive's poses; AdvanceLerp shows the copy a moment behind them.
                if (HeldStepOff_() && !drive.isTrashMirror) drive.ring.Clear();   // every pose is set: a snap
                BeginLerpToPose(drive, ue_wrap::FVector{pose.x, pose.y, pose.z},
                                ue_wrap::FRotator{pose.pitch, pose.yaw, pose.roll}, nowMs);
                drive.lastApplyMs = nowMs;
                coop::dev::swinger_drill::NotePropPose(slot, pose, drive.actor, drive.mesh);
                coop::dev::two_hands_drill::NotePropPose(slot, pose, drive.actor);
                // The first 3 and every 60th target per slot.
                static std::array<uint64_t, coop::players::kMaxPeers> sApplyCount{};
                const uint64_t n = ++sApplyCount[slot];
                if (n <= 3 || (n % 60) == 0) {
                    UE_LOGI("remote_prop: slot %d drive #%llu -> target(%.1f, %.1f, %.1f) rot(%.1f, %.1f, %.1f)%s",
                            slot, static_cast<unsigned long long>(n),
                            pose.x, pose.y, pose.z, pose.pitch, pose.yaw, pose.roll,
                            drive.isTrashMirror ? " [trash]" : "");
                }
            } else if (drive.actor) {
                // The cached actor died (a level unload or GC).
                UE_LOGW("remote_prop: slot %d cached actor no longer live -- dropping drive", slot);
                EndSlotDrive(slot, /*released=*/false);
            }
        }
        // The interpolation advances every tick, pose or no pose: a smooth follow between sends,
        // and a stream gap freezes at the last target. Asked at rest too: a prop's copy the game moved goes back to the hand.
        // Not a trash mirror's: a clump that comes to rest unpiled sends no release, so this drive outlives the hand and
        // would pin the clump against the next roll. Nor a copy another drive writes too: a door two players pull shows the
        // hand that moves, where the hand at rest, putting it back each tick, would hold it still.
        if (CopyMayBeWritten(drive))
            AdvanceLerp(drive, nowMs, drive.isTrashMirror || (IsActorDrivenByOtherThan(drive.actor, slot) && !TwoHandsRed_())
                                          ? Astray::Leave : Astray::PutBack);
        // The stream-stop release, for a held item that is not a trash mirror: 500 ms of silence is a release.
        // A trash mirror freezes through a gap and releases only on the reliable edge (a throw, a
        // ToPile convert, a disconnect), so a hitch mid-walk no longer drops the carried pile.
        if (drive.actor && !drive.isTrashMirror && (nowMs - drive.lastApplyMs) > 500) {
            UE_LOGI("remote_prop: slot %d implicit release (%llu ms since last PropPose)",
                    slot, static_cast<unsigned long long>(nowMs - drive.lastApplyMs));
            void* liveA = drive.LiveActor();
            // As at a release: a copy another drive has stays parked for it.
            if (!DrivenElsewhere(liveA, slot)) coop::prop_park::Unpark(liveA, drive.mesh, !StickHoldsPhysicsOff(liveA));
            EndSlotDrive(slot, /*released=*/true);
        }
        // The physics receiver's re-latch (docs/coop-sync-doctrine.md, parking): a driven copy stays
        // kinematic when the game here turns its simulation back on. A flag verb's init() recomputes
        // it from the flags, as this peer's own laptop exit does to a chair another peer carries, and
        // Blueprints call SetSimulatePhysics directly too (the drive's own eject among them), so the
        // state is read each tick rather than one verb hooked: one call per driven prop, a tick's lag.
        // The prop drive only: the clump has no such verb. A door the local player drags is simulating
        // because that drag turned it on, so the re-latch leaves it until the next pose's drag check ends the drive.
        if (drive.mesh && drive.LiveActor() && ue_wrap::engine::IsComponentSimulatingPhysics(drive.mesh) &&
            !LocalDragsDoor(drive.LiveActor(), slot, hold.driveGen)) {
            coop::prop_park::Park(drive.LiveActor(), drive.mesh);
            WriteShown(drive);   // back from where the game's physics took it
            if (++hold.relatches == 1) {
                UE_LOGI("remote_prop: slot %d hold %u -- the game turned simulation back on under the drive; "
                        "re-latched kinematic", slot, static_cast<unsigned>(hold.driveGen));
            } else if (hold.relatches == kRelatchLoud) {
                UE_LOGW("remote_prop: slot %d hold %u -- re-latched %u times: something here keeps switching the "
                        "driven copy's simulation back on", slot, static_cast<unsigned>(hold.driveGen),
                        static_cast<unsigned>(hold.relatches));
            }
        }
    }
}

void StepDrives() {
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::StepDrives)");
    const uint64_t nowMs = NowMs();
    for (ActiveDrive& drive : g_drives) {
        if (SlideMayWrite(drive)) AdvanceLerp(drive, nowMs, Astray::Leave);
    }
}

void SetReleaseListener(ReleaseListener fn) {
    UE_ASSERT_GAME_THREAD("remote_prop::SetReleaseListener");
    g_releaseListener = fn;
}

void CloseHold(int slot, uint16_t holdGen) {
    UE_ASSERT_GAME_THREAD("g_holds (remote_prop::CloseHold)");
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers) || holdGen == 0) return;
    HoldGate& h = g_holds[slot];
    if (h.haveClosed && !GenAfter(holdGen, h.closedGen)) return;  // an older close changes nothing
    h.closedGen = holdGen;
    h.haveClosed = true;
}

void OnRelease(int senderSlot, const coop::net::PropReleasePayload& payload, void* localPlayer, bool replayed) {
    // Reads and clears the sender's drive; dispatched from event_feed on the game thread.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::OnRelease)");
    if (payload.throwSeq != 0 && !replayed) ++g_throwReleases;
    const std::wstring keyW = KeyToWString(payload.key);
    coop::swinger_join_pose::Forget(keyW);   // a release is newer than a connect pose parked for this lid
    const float linSpeedSq = payload.linVelX * payload.linVelX +
                             payload.linVelY * payload.linVelY +
                             payload.linVelZ * payload.linVelZ;
    const float linSpeed = std::sqrt(linSpeedSq);
    UE_LOGI("remote_prop: RELEASE wire '%ls' eid=%u ctx=%u hold=%u flags=0x%02x linVel=(%.1f, %.1f, %.1f) "
            "|v|=%.1f cm/s angVel=(%.1f, %.1f, %.1f) deg/s",
            keyW.c_str(), payload.elementId, static_cast<unsigned>(payload.ctx),
            static_cast<unsigned>(payload.holdGen), static_cast<unsigned>(payload.physFlags),
            payload.linVelX, payload.linVelY, payload.linVelZ, linSpeed,
            payload.angVelX, payload.angVelY, payload.angVelZ);
    // The release closes its hold, even one dropped as stale below, so a pose of it still in flight
    // starts nothing.
    CloseHold(senderSlot, payload.holdGen);
    // A hold the host refused drove no copy, and the prop is the kept hold's: its release lets go of nothing.
    if (senderSlot >= 0 && senderSlot < static_cast<int>(coop::players::kMaxPeers) && payload.holdGen != 0 &&
        g_holds[senderSlot].haveDenied && g_holds[senderSlot].deniedGen == payload.holdGen) {
        UE_LOGI("remote_prop: RELEASE of slot %d hold %u, which the host refused -- nothing to apply", senderSlot,
                static_cast<unsigned>(payload.holdGen));
        return;
    }
    // A stale trash release (ctx older than the entity's last transition) is dropped, so a throw
    // delayed past a re-pile or re-grab never applies velocity to the re-skinned entity. ctx 0 or
    // eid 0 (a keyed release) is always fresh.
    if (payload.elementId != 0 &&
        !coop::trash_channel::IsInboundStreamCtxFresh(payload.elementId, payload.ctx, /*requireCurrentGen=*/false)) {
        UE_LOGI("[PILE] CLIENT DROP stale release eid=%u ctx=%u (older than E's last transition)",
                payload.elementId, static_cast<unsigned>(payload.ctx));
        return;
    }
    // The releasing peer is the envelope's sender slot, not a key scan: first-match-wins over
    // lastKey would clear the wrong slot when two slots briefly held the same key.
    void* propActor = nullptr;
    void* meshToActOn = nullptr;
    int releasedSlot = -1;
    if (senderSlot >= 0 && senderSlot < static_cast<int>(coop::players::kMaxPeers)) {
        const ActiveDrive& d = g_drives[senderSlot];
        // The slot's drive must carry this key and, for a clump (key None matches any clump), this
        // eid; otherwise the cache is stale and the fresh resolve below applies. Without the eid
        // check a late throw of one clump would land on the next clump the slot grabbed.
        const bool driveHasIt = d.actor && KeyMatchesCache(senderSlot, payload.key) &&
                                (payload.elementId == 0 || d.lastEid == payload.elementId);
        if (driveHasIt && payload.holdGen != 0 && GenAfter(g_holds[senderSlot].driveGen, payload.holdGen)) {
            // The holder took the prop again before this release arrived: its new hold owns it.
            UE_LOGI("remote_prop: RELEASE of hold %u after hold %u took the same prop -- nothing to apply",
                    static_cast<unsigned>(payload.holdGen), static_cast<unsigned>(g_holds[senderSlot].driveGen));
            return;
        }
        if (driveHasIt) {
            releasedSlot = senderSlot;
            propActor = d.LiveActor();  // null if the cached actor died; every apply below then no-ops
            meshToActOn = d.mesh;
        }
    }
    if (releasedSlot < 0) {
        void* prop = ResolveKeyedActor(keyW);
        if (prop) {
            // No drive entry carries this key and eid: a keyed prop resolves from the live world.
            propActor = prop;
            meshToActOn = ue_wrap::prop::GetStaticMesh(prop);
        } else if (payload.elementId != 0) {
            // A clump whose slot already moved on resolves by eid, so its throw still lands on the
            // right entity.
            if (void* prop2 = ResolveLiveActorByEid(payload.elementId)) {
                propActor = prop2;
                meshToActOn = ue_wrap::prop::GetStaticMesh(prop2);
            }
        }
    }
    // No copy here yet, and the prop's spawn waits for the snapshot bracket's end: the newest release is kept for the
    // bind. The relay to the other clients ran before this function, and the hold closed above.
    if (!propActor && releasedSlot < 0 &&
        coop::props::bracket_position_wait::KeepIfWaiting(payload.key, coop::props::bracket_position_wait::Kept::Release,
                                                          &payload, sizeof(payload), senderSlot))
        return;
    // Whether the sender is the holder of this prop: its drive carried the key, or (the implicit release: the poses
    // stopped, the drive was reset, and the reliable release arrives after) the hold it closes is the one whose drive
    // started on THIS prop. The hold gate outlives the drive's reset and records the prop beside the generation, so a
    // hold of one prop does not vouch for a release of another. A release with no pose at all passes neither test.
    const bool lastHolder = releasedSlot >= 0 || HoldDroveProp(senderSlot, payload.holdGen, payload.key, payload.elementId);
    // [dev] A drill's witness of a client's release reaching the host, before the copy is written (and before the let-go's
    // own coast opens a row).
    if (g_releaseListener && propActor && senderSlot >= 1 && coop::prop_element_tracker::SessionIsHost()) {
        const coop::element::ElementId heldEid = coop::element::Registry::Get().EidForActor(propActor);
        if (heldEid != coop::element::kInvalidId && heldEid != 0u)
            g_releaseListener(static_cast<uint32_t>(heldEid), static_cast<uint8_t>(senderSlot));
    }
    void* thrownActor = nullptr;   // set where the release simulates the copy: the one branch an election follows
    // Someone else moves the prop -- this peer's own player, another slot's drive, the host's
    // driven-prop channel parking it: that owner has its physics and its flags, and this release
    // closes its own hold, clears its own drive and moves nothing. This slot's drive left the copy
    // kinematic, which this peer's own grab cannot hold, so a grab here gets its body back.
    const bool localGrab = GrabbedBy(localPlayer, propActor);
    const bool otherOwner = DrivenElsewhere(propActor, releasedSlot);
    if (localGrab || otherOwner) {
        UE_LOGI("remote_prop: RELEASE of hold %u for %p, which %s has now -- nothing to apply",
                static_cast<unsigned>(payload.holdGen), propActor,
                otherOwner ? "another drive" : "this peer's own grab");
        if (releasedSlot >= 0) {
            if (localGrab && !otherOwner)
                coop::prop_park::Unpark(propActor, meshToActOn,
                                        !StickHoldsPhysicsOff(propActor) && !HostAuthorsTrashBody(propActor));
            EndSlotDrive(releasedSlot, /*released=*/true);   // this hold's hand let go, whoever has the copy now
        }
        return;
    }
    // The release writes the copy's pose and physics below: a client that syncs the prop loses it first, as to a host
    // verb. A no-op off the host and for a prop with no client row.
    if (propActor) coop::prop_drive_host::OverrideClientSyncer(propActor, "client release");
    // A wall-attachable already stuck here was stuck by its stick, which arrived first on the same lane,
    // and the component's own re-trace placed it; read before the converge below, which freezes a
    // copy whose stick did not land here and must not be taken for one.
    const bool stuckOnWall = StickHoldsPhysicsOff(propActor) && coop::prop_stick_sync::IsWallAttachable(propActor);
    // The holder's frozen and sleep at the release edge, before the physics decision below reads
    // them. A grab that reached this copy through no pose still ends unfrozen here, and a hold that
    // ended in a drive slot or a mount ends frozen here too. The host authors a trash body's physics.
    if (propActor && !HostAuthorsTrashBody(propActor))
        coop::prop_wire_parity::ConvergeFrozenSleep(propActor, payload.physFlags);
    // Where the holder's copy was at the edge: this copy lets go from there even when the hold's last
    // poses were lost, or none arrived, and a hold that ended frozen stays where it ended, which is
    // where the holder's slot or mount put it -- all but a copy its stick placed. The host authors a
    // trash body's place.
    if (propActor && payload.hasPose && !HostAuthorsTrashBody(propActor) && !stuckOnWall) {
        coop::prop_wire_parity::NoteCorrection(propActor, ue_wrap::FVector{payload.locX, payload.locY, payload.locZ},
                                               "release-pose");
        ue_wrap::engine::SetActorLocation(propActor, ue_wrap::FVector{payload.locX, payload.locY, payload.locZ});
        ue_wrap::engine::SetActorRotation(propActor,
                                          ue_wrap::FRotator{payload.rotPitch, payload.rotYaw, payload.rotRoll});
        // The registry reverse, not GetPropElementIdForActor (locals only), and not payload.elementId
        // (0 for a keyed prop): a correction armed on this copy is keyed by the host's eid.
        const coop::element::ElementId heldEid = coop::element::Registry::Get().EidForActor(propActor);
        if (heldEid != coop::element::kInvalidId && heldEid != 0u)
            coop::element::quiescence_drain::SupersedePosCorrection(heldEid, "hold release");
    }
    // A release with no pose of its own lets go from the newest one, not from where the slide stands.
    if (releasedSlot >= 0 && !payload.hasPose && !HostAuthorsTrashBody(propActor) && !StickHoldsPhysicsOff(propActor))
        SettleAtNewest(g_drives[releasedSlot]);
    if (StickHoldsPhysicsOff(propActor)) {
        // The prop froze while held -- a wall-attachable's stick, a slot's insert, a mount: no
        // physics re-enable and no velocity, it stays where it froze; the drive cache still clears,
        // and a Character the park stopped moves again.
        UE_LOGI("remote_prop: RELEASE for a prop frozen or static here %p -- physics stays off",
                propActor);
        coop::prop_park::Unpark(propActor, meshToActOn, /*rootSimulates=*/false);
        meshToActOn = nullptr;
        propActor = nullptr;
    }
    // A thrown trash mirror is not simulated here: local physics would diverge from the host's
    // trajectory, and the host streams the clump's flight as poses until it re-piles. It freezes at
    // the release pose until that stream or the host's ToPile convert moves it; the swing plays.
    if (propActor && HostAuthorsTrashBody(propActor)) {
        if (propActor && payload.throwSeq != 0) {
            coop::prop_sound::PlayThrowWhoosh(propActor);
            ++g_whooshes;
        }
        if (propActor) ClearAnyDriveFor(propActor);  // stop the carry drive; freeze in place
        UE_LOGI("[PILE] CLIENT trash throw eid=%u |v|=%.1f cm/s -- frozen at release (no local physics); "
                "the host's pose stream and its ToPile convert place it",
                payload.elementId, linSpeed);
    } else if (meshToActOn && ue_wrap::swinger::IsSwinger(propActor)) {
        // A door: no throw. Jointed to a parent the stream still has parked, it is let go after the parent
        // (prop_child_release.h), not dragged by it.
        void* const parent = E::ParentActorOf(propActor);
        if (parent && coop::prop_drive_stream::IsParked(parent))
            coop::prop_child_release::Defer(propActor, parent);
        else {
            coop::prop_child_release::Forget(propActor);   // a wait left by an earlier release is stale
            coop::prop_park::Unpark(propActor, meshToActOn, /*rootSimulates=*/true);
        }
    } else if (meshToActOn) {
        // Simulate first, then the velocities: a kinematic body ignores a velocity write.
        thrownActor = propActor;
        coop::prop_park::Unpark(propActor, meshToActOn, /*rootSimulates=*/true);
        ue_wrap::engine::SetComponentLinearVelocity(meshToActOn, payload.linVelX, payload.linVelY, payload.linVelZ);
        ue_wrap::engine::SetComponentAngularVelocity(meshToActOn, payload.angVelX, payload.angVelY, payload.angVelZ);
        if (payload.throwSeq != 0) {   // the throw arms read the launch this copy was given
            ++g_releaseLaunches;
            g_lastReleaseLaunch = linSpeed;
        }
        // The throw fires for a release the holder numbered (throwSeq: its game ran throwShit), so a passive drop stays
        // silent: the prop's own thrown event (subclass hooks) and the receiver-side swing, since the native swing
        // plays only in the thrower's input chain.
        if (propActor && payload.throwSeq != 0) {
            ue_wrap::prop::CallPropThrown(propActor, localPlayer);
            coop::prop_sound::PlayThrowWhoosh(propActor);
            ++g_whooshes;
            UE_LOGI("remote_prop: fired Aprop_C.thrown(player=%p) + swing whoosh -- throw seq %u, launch speed %.1f cm/s",
                    localPlayer, static_cast<unsigned>(payload.throwSeq), linSpeed);
        }
    } else if (propActor) {  // validated-or-null since assignment (LiveActor / fresh resolve)
        // A printed object, no prop_C, comes through here too: it keeps its collision, so the next hand can take it,
        // and the host's rest read places every copy (printer_sync).
        static const bool s_noQuery = coop::config::ResolveFlag(coop::config_registry::rows::prn_letgo_noquery);
        const bool printed = ue_wrap::printed_model::IsObject(propActor) && !s_noQuery;
        // The clump mirror flies through the generic root physics with PhysicsOnly collision: it
        // falls, lands and rests, but the query facet is off so the host's grab trace cannot pick
        // up the resting mirror in the seconds before the owner's authoritative pile arrives (that
        // grab minted a real clump on top of the pile). The landed pile is a separate spawn with
        // the default collision.
        if (!printed)
            ue_wrap::engine::SetActorRootCollisionEnabled(propActor, 2 /*PhysicsOnly -- lands but ungrabbable*/);
        coop::prop_park::Unpark(propActor, nullptr, /*rootSimulates=*/true);
        ue_wrap::engine::SetActorRootPhysicsVelocity(
            propActor,
            ue_wrap::FVector{payload.linVelX, payload.linVelY, payload.linVelZ},
            ue_wrap::FVector{payload.angVelX, payload.angVelY, payload.angVelZ});
        if (printed)
            UE_LOGI("remote_prop: slot %d let go of printed object eid=%u, |v|=%.1f cm/s -- it falls here and can be taken",
                    senderSlot, payload.elementId, linSpeed);
        else UE_LOGI("[PILE] CLIENT applied THROW eid=%u -> clump mirror physics on + velocity |v|=%.1f cm/s (actor=%p) "
                "-- it now flies + lands; the host's LAND convert will re-skin it to a pile",
                payload.elementId, linSpeed, propActor);
        // The swing for the clump too (every throw plays it, whatever the prop), above the same
        // speed gate.
        if (payload.throwSeq != 0) {
            coop::prop_sound::PlayThrowWhoosh(propActor);
            ++g_whooshes;
        }
    }
    // Only the released slot clears.
    if (releasedSlot >= 0) EndSlotDrive(releasedSlot, /*released=*/true);   // a drive row's yield waits on this edge
    // The election, after the drive is cleared (a prop under a slot's drive opens no row) and only where the release
    // simulated the copy here: the thrower is the prop's syncer from now, and the host's copy follows its rows. Only the
    // prop's last holder is elected; any other slot's release has applied as it always did and elects nothing.
    bool elected = false;
    if (thrownActor && payload.throwSeq != 0 && senderSlot >= 1 && coop::prop_element_tracker::SessionIsHost()) {
        ue_wrap::FVector at{payload.locX, payload.locY, payload.locZ};
        if (!lastHolder) {
            UE_LOGI("remote_prop: slot %d's throw seq %u is not the last holder's release of this prop -- applied, not elected",
                    senderSlot, static_cast<unsigned>(payload.throwSeq));
        } else if (payload.hasPose || E::TryGetActorLocation(thrownActor, at)) {
            const float start[3] = {at.X, at.Y, at.Z};
            elected = coop::prop_syncer_host::ElectSyncer(thrownActor, static_cast<uint8_t>(senderSlot), payload.throwSeq,
                                                          start, NowMs(), /*reachJudged=*/false);
        }
    }
    // A release no client was elected to fly (a drop, a set-down, a throw whose election was refused): the host's copy
    // flies it and its stream carries every other copy to the host's rest, where each peer's own fall would have landed
    // it somewhere of its own. The releasing client's copy, which flew on from the release, is parked on the first row.
    if (thrownActor && !elected && senderSlot >= 1 && coop::prop_element_tracker::SessionIsHost())
        coop::prop_drive_host::CoastLetGo(thrownActor, payload.throwSeq != 0 ? "client throw (not elected)" : "client release");
}

namespace {

// The wire-received Prop mirrors live in the shared PropMirrors manager beside the tracker's local
// rows: a mirror is bound at the sender's eid (a foreign allocation range) and releases through
// Registry::UnregisterMirror, never FreeId; a converged actor carries both a local row and a
// mirror row, and the ranges keep them apart. Every drain here is mirror-only, so the locals
// survive a reconnect.
using coop::element::PropMirrors;   // canonical accessor (coop/element/mirror_managers.h)

}  // namespace [spawn helpers / mirror-manager]

// The named bind entry (OnSpawn, OnConvert, the kerfur materialise); it forwards to
// CreateOrAdoptPropMirror, the one collision-reconciling create path. A re-bind of the same
// (eid, actor) is a no-op; rebindInPlace is the morph.
void RegisterPropMirror(coop::element::ElementId eid,
                        void* actor,
                        const std::wstring& key,
                        const std::wstring& cls,
                        int senderSlot,
                        bool rebindInPlace) {
    coop::element::CreateOrAdoptPropMirror(eid, actor, key, cls, senderSlot, rebindInPlace);
    // A pile bound after its look arrived takes the look here (coop/props/pile_look.h) -- when the
    // bind took: the create path can refuse one (a steal across rows, a 1:1 conflict, the host
    // authority wall), and then `actor` is not this eid's and must not wear its look.
    auto* row = coop::element::Registry::Get().Get(eid);
    if (row && row->HoldsLive(actor)) {
        coop::pile_look::OnBound(static_cast<uint32_t>(eid), actor);
        coop::roll_bound::OnBound(static_cast<uint32_t>(eid), actor);  // a guest's lay under way learns its dropped roll's id
        coop::drive_payload_sync::OnBound(static_cast<uint32_t>(eid), actor, senderSlot);  // a data drive's row, by its author
        coop::family_prop::Bound(eid, actor);  // the brain-off copy's set-up; no-op for every other prop
        coop::walker_state_client::OnBound(actor, key);  // a walker copy takes the host's held pose and hunt
        coop::prop_act_state::Retry(actor, static_cast<uint32_t>(eid));  // a state family copy takes the state held for it
        coop::roomba_sync::OnBound(static_cast<uint32_t>(eid), actor, cls.c_str());  // a cleaner copy joins the brush list and takes its held state
        coop::miner_sync::OnBound(static_cast<uint32_t>(eid), actor);  // a mining rig copy takes the state the host sent before it was here
        coop::chair_seat::OnBound(static_cast<uint32_t>(eid));  // a chair copy takes the players the host said sit on it
        coop::physmods_ask::OnBound(static_cast<uint32_t>(eid), actor);  // a module let go at a module slot is asked now
        coop::bucket_sync::OnBound(static_cast<uint32_t>(eid), actor);  // a bucket or bag copy takes the row the host sent before it was here
        coop::dingus_sync::OnBound(actor, key);  // a dingus copy under a found key goes quiet at its bind, on every role
        coop::bury_client::OnPropBound(static_cast<uint32_t>(eid), actor);  // a grab mound parked for this prop buries it, once
        coop::kerfur_held::OnPropBound(static_cast<uint32_t>(eid), actor);  // a kerfur copy that waits for it holds it
        coop::element::bind_wait::OnBound(static_cast<uint32_t>(eid));  // messages held for this eid replay at the next Pump
        coop::props::container_act_host::overlap::OnBound(actor);  // an overlap put that waited for this prop's id is judged at the next tick
        coop::atv_drill_events::NoteMirrorBound(cls, actor);  // [dev] the ATV drill's arrival of a host-spawned battery; one compare with the row off
    } else if (!row && actor && eid != 0 && eid != coop::element::kInvalidId) {
        // Refused and rowless: no retry runs inside the create path, so messages for the eid wait here until a
        // later bind, a destroy of it, or the world change.
        coop::element::bind_wait::MarkDeferred(static_cast<uint32_t>(eid), "the create path refused the bind");
    }
}

// The eid bound to `actor` among the Prop elements: the mirror-side fallback the chipPile grab
// hook uses when a client grabs a host-owned pile, whose mirror is not in the forward map. O(n):
// a snapshot under the manager lock, then a lock-free walk that reads GetActor and GetId only. For
// the grab edge and the spawn receiver's steal gate; a caller that runs per swing or per candidate
// asks Registry::EidForActor, which is O(1).
coop::element::ElementId ResolveMirrorEidByActor(void* actor, bool wireMirrorOnly) {
    if (!actor) return coop::element::kInvalidId;
    std::vector<coop::element::Prop*> snap;
    PropMirrors().Snapshot(snap);
    for (coop::element::Prop* p : snap) {
        if (!p || p->GetActor() != actor) continue;
        // wireMirrorOnly skips the local rows: an actor can carry a local row and a wire row, and
        // the unordered walk picked either.
        if (wireMirrorOnly && !p->IsMirror()) continue;
        return p->GetId();
    }
    return coop::element::kInvalidId;
}

namespace {  // [spawn helpers continued]

// Full-teardown drain, mirrors only: the manager also owns the tracker's local rows, which must
// survive a reconnect (the keyed-prop seed scan runs once per process). Each drained mirror's
// dtor unregisters it.
size_t DrainWirePropMirrors() {
    return PropMirrors().DrainMirrorsOnly();
}


}  // namespace


namespace {
// The hostile drill's red `eid_type_off`: an eid resolves to its actor whatever the element's
// type, the read this function had before it named the Prop type. Off in every other run.
bool EidTypeCheckOff_() {
    static const bool s = coop::config::ResolveEnum(coop::config_registry::rows::hostile_drill) == "eid_type_off";
    return s;
}
}  // namespace

// A Prop element id to its live actor, or null; the clump is identified this way, its key never
// sticks. An eid of any other element type (an NPC, a player) names no prop and resolves to null.
// Shared with the destroy TU.
void* ResolveLiveActorByEid(uint32_t eid) {
    if (eid == 0 || eid == coop::element::kInvalidId) return nullptr;
    if (!EidTypeCheckOff_()) return coop::element::LivePropActor(eid);
    coop::element::Element* e = coop::element::Registry::Get().Get(eid);
    if (!e) return nullptr;
    void* actor = e->GetActor();
    // IsLiveAt, not IsLive: the actor is engine-owned and unrooted, so a GC pass since the
    // pose was queued may have freed it; only the cached GUObjectArray slot is read.
    return (actor && e->HoldsLive(actor)) ? actor : nullptr;
}

void EndAnyHoldOn(void* actor) {
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::EndAnyHoldOn)");
    if (!actor) return;
    for (int s = 0; s < static_cast<int>(coop::players::kMaxPeers); ++s) {
        if (g_drives[s].actor != actor) continue;
        CloseHold(s, g_holds[s].driveGen);
        UE_LOGI("remote_prop: slot %d hold %u ends where the prop was taken from the hand (%p)", s,
                static_cast<unsigned>(g_holds[s].driveGen), actor);
        EndSlotDrive(s, /*released=*/false);
    }
}

uint16_t HoldGenOf(int slot) {
    UE_ASSERT_GAME_THREAD("g_holds (remote_prop::HoldGenOf)");
    return slot >= 0 && slot < static_cast<int>(coop::players::kMaxPeers) ? g_holds[slot].driveGen : uint16_t{0};
}

void EndDriveForPut(int slot) {
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::EndDriveForPut)");
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    ActiveDrive& d = g_drives[slot];
    if (!d.actor) return;
    if (void* const live = d.LiveActor())
        coop::prop_park::Unpark(live, d.mesh, !StickHoldsPhysicsOff(live));
    EndSlotDrive(slot, /*released=*/false);
}

void ClearAnyDriveFor(void* actor) {
    // Every slot's drive on `actor` clears so nothing drives a destroyed actor next tick; the
    // adoption sweep destroys through the same contract.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::ClearAnyDriveFor)");
    if (!actor) return;
    for (int s = 0; s < static_cast<int>(coop::players::kMaxPeers); ++s) {
        if (g_drives[s].actor == actor) {
            UE_LOGI("remote_prop: actor %p was under active kinematic drive (slot %d) -- clearing drive cache", actor, s);
            EndSlotDrive(s, /*released=*/false);
        }
    }
}

void ForceRelease() {
    // Every slot's drive clears, on disconnect (from Tick) and on aggregate teardown; a single slot
    // goes through OnDisconnectForSlot.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::ForceRelease)");
    // A slot's generations are its holder's; the next session's holder counts its own.
    g_holds.fill({});
    ResetWireDestroys();
    int released = 0;
    for (int s = 0; s < static_cast<int>(coop::players::kMaxPeers); ++s) {
        ActiveDrive& d = g_drives[s];
        if (!d.actor) continue;
        // A trash mirror retires whole (drives evicted, destroyed if we made it, unbound, the pin
        // released after the destroy), never through ConsumeLocalActor, which would leave a rooted
        // PendingKill actor anchoring its world. Retire clears this drive.
        if (d.isTrashMirror) {
            coop::trash_mirror::Retire(d.lastEid, /*authoritative=*/false);
            ++released;
            continue;
        }
        // A prop or a printed object goes back to physics and persists; a clump mirror is destroyed (transient, and its
        // holder's death-watch is gone). IsLiveAt: on the quit-to-menu path the world is dying
        // and a recycled slot passes plain IsLive, landing the physics call on a foreign occupant.
        if (R::IsLiveAt(d.actor, d.actorIdx)) {
            if (StaysWhenHolderLeaves(d)) {
                GiveBackAtEnd(d, d.actor, s, /*simulate=*/true);
            } else {
                ConsumeLocalActor(d.actor);
            }
        }
        EndSlotDrive(s, /*released=*/true);
        ++released;
    }
    if (released > 0) {
        UE_LOGI("remote_prop: force-release on disconnect/teardown (%d active drive(s) cleared)", released);
    }
    // The mirror-only drain; each dtor returns its foreign-range Registry slot.
    const size_t mirrorsDrained = DrainWirePropMirrors();
    if (mirrorsDrained > 0) {
        UE_LOGI("remote_prop: force-release drained %zu wire-received Prop mirror(s)",
                mirrorsDrained);
    }
}

namespace {
// The leaver's drive ends here, never released: a leaver's hand lets go of nothing a drive row's yield waits on.
void EndLeaversDrive(int peerSlot) {
    ActiveDrive& d = g_drives[peerSlot];
    if (!d.actor) return;
    // A held trash mirror retires whole, as in ForceRelease. Normally
    // trash_mirror::OnDisconnectForSlot already retired it (it runs first in DisconnectSlot) and
    // the drive is empty; Retire is idempotent.
    if (d.isTrashMirror) {
        coop::trash_mirror::Retire(d.lastEid, /*authoritative=*/false);  // clears this drive via ClearAnyDriveFor
        UE_LOGI("remote_prop: peer slot %d disconnected -- retired the held trash mirror eid=%u", peerSlot, d.lastEid);
        return;
    }
    const bool live = R::IsLiveAt(d.actor, d.actorIdx);
    if (live && StaysWhenHolderLeaves(d)) {
        // A world prop goes back to physics and persists; by-index, for the recycled-slot hazard
        // above.
        GiveBackAtEnd(d, d.actor, peerSlot, /*simulate=*/true);
        UE_LOGI("remote_prop: peer slot %d disconnected -- releasing held prop (key='%s')",
                peerSlot, d.lastKey.c_str());
    } else if (d.mesh || !live) {
        UE_LOGI("remote_prop: peer slot %d disconnected -- held prop already dead (skip release)",
                peerSlot);
    } else {
        // A clump mirror whose holder left mid-carry is destroyed here, since the death-watch that
        // would despawn it lived on the holder; otherwise it lingers as a frozen floating ball.
        ConsumeLocalActor(d.actor);
        UE_LOGI("remote_prop: peer slot %d disconnected mid-carry -- destroyed held clump mirror %p (no leak)",
                peerSlot, d.actor);
    }
    EndSlotDrive(peerSlot, /*released=*/false);
}
}  // namespace

void OnDisconnectForSlot(int peerSlot) {
    // Clears one slot's drive, from net_pump::Tick's per-slot disconnect edge.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::OnDisconnectForSlot)");
    if (peerSlot < 0 || peerSlot >= static_cast<int>(coop::players::kMaxPeers)) return;
    coop::prop_hold_claim::OnSlotLeft(peerSlot);
    coop::bucket_sync::OnSlotLeft(peerSlot);
    // Ledger rows are keyed by slot and slots recycle lowest-free, so the leaver's counts must not
    // reach the next occupant; cleared before the early return, since a slot can have rows without
    // a drive.
    if (const size_t droppedRows = coop::unresolved_pose_ledger::ResetSlot(peerSlot)) {
        UE_LOGI("remote_prop: peer slot %d disconnect -- dropped %zu unresolved-pose row(s)",
                peerSlot, droppedRows);
    }
    // This peer's wire mirrors drain now rather than at full teardown (a rejoin or a recycled eid
    // would collide); mirror-only and owner-slot filtered, before the early return.
    const size_t drainedMirrors = PropMirrors().DrainMirrorsForSlot(peerSlot);
    if (drainedMirrors > 0) {
        UE_LOGI("remote_prop: peer slot %d disconnect -- drained %zu wire prop mirror(s)",
                peerSlot, drainedMirrors);
    }
    EndLeaversDrive(peerSlot);
    // The leaver's generations must not gate the slot's next occupant, whose counter need not start
    // above them; cleared after the drive ends, which names its hold by them.
    g_holds[peerSlot] = {};
}

namespace dev {
uint32_t ThrowReleasesReceived() { return g_throwReleases; }
uint32_t ThrowWhooshesPlayed() { return g_whooshes; }
uint32_t ReleaseLaunchesApplied() { return g_releaseLaunches; }
float LastReleaseLaunch() { return g_lastReleaseLaunch; }
}  // namespace dev

}  // namespace coop::remote_prop
