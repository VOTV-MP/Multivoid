// coop/creatures/piramid_sync.h -- the walking-pyramid (piramid2_C) event mirror lane.
//
// The pyramid rides the GENERIC rails for four of its five axes -- spawn/pose/despawn =
// world_actor_sync (piramid2_C on kWorldActorAllowlist), the 4 killerwisps + their deaths =
// npc lane, event identity = event_fire_sync verdict ('piramid' no-replay), registry parity =
// the mirror's own native BeginPlay/Destroyed setEvent(true/false). This lane owns ONLY the
// one axis no generic rail carries: the pyramid's BRAIN (host-random AI) and the GATHER
// choreography relay. It is the second event-specific choreography lane (killerwisp-vs-peers
// was the first); a shared "brainy event actor" helper gets extracted when a third lane
// proves the common shape. Player-facing behaviour: docs/events-and-weather.md.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct PyramidGatherPayload;
}

namespace ue_wrap::facts { class Function; }

namespace coop::piramid_sync {

// The brain's bodies the gate refuses on a client: seeWisps / checkIfReached / randLoc (every walk-to
// caller), changeLook, the 1 Hz RANDOM head-wander re-roll, which is a STREAMED axis because left free the
// heads and searchlight diverge visibly between peers.
// ReceiveTick stays ALIVE, deliberately: the per-tick gather-beam params, head look-at and hover-Z smoothing
// are pure derivations of mirrored state, and march/turn are structurally zero once the walks are refused,
// because isWalking/multiplyWalk can never latch. The 30 s ping stays alive, per-viewer only.
inline constexpr size_t kBrainRowCount = 4;

// Watch the brain's four bodies and the wisp's gather by name at the script gate; the gate resolves a name
// watch of a class's own body when the class loads, so nothing waits on a pyramid. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Drive the watches' name resolve until each is live (said once): the gate's own settle. Every gameplay tick; a flag test
// once they are.
void Tick();

// CLIENT, game thread, as a world-actor mirror finishes materialising (after its BeginPlay, and after the
// world-actor sync parked it tick-off): a pyramid has its actor tick given back, since the world-actor sync
// parks every generic mirror and the pyramid's tick carries the beams, the look-at and the hover smoothing.
// Says once when a brain watch is not live yet, which means the mirror's own brain runs.
void OnMirrorMaterialized(void* actor);

// HOST, game thread, at a joiner's world-ready edge (subsystems::ConnectReplayForSlot,
// AFTER world_actor_sync and npc_sync queued their snapshots so the mirrors will exist):
// if a gather is in flight RIGHT NOW -- read off the live actors, whose `gathering` flag
// is latched and whose wispTarget still resolves -- re-send PyramidGather ToSlot. That is the lane's
// late-join answer (docs/events-and-weather.md): without it a join DURING the roughly 10 s
// gather misses the whole choreography, because the gather's relay is sent once, when the wisp is
// gathered, before this peer connected.
void QueueConnectBroadcastForSlot(int slot);

// Clear per-session state (the commit facts, counters, target memo). The watches stay for the
// process, role- and session-gated inside (the npc/world_actor shape).
void OnDisconnect();

// Wire receiver (client): apply the host's gather at once. Called on the game thread
// (event_dispatch_entity posts it).
//
// Both mirrors are resolved, the native inputs the host held at ITS commit are staged
// (wispTarget + isWalking), and the pyramid's event graph is entered at the gather's commit
// (ExecuteUbergraph_piramid2, entry 6733, past the reached-check's distance test), so the game's
// OWN bytecode runs the whole choreography -- the wisp's gather, the latch, the montage, its
// notifies, beams, timelines, wisp freeze. Nothing is reimplemented, and none of the four brain
// bodies runs. A mirror that is not bound yet holds the gather in bind_wait when its bind is
// deferred (a mirror whose class is loading, as a joiner's can be), and an eid that is not
// deferred has no mirror coming: the gather is counted and dropped. The 'del' notify's local wisp
// destroy CONVERGES with the npc lane's authoritative EntityDestroy: a client mirror is never in
// npc_sync's host reverse map, so there is no echo, and whichever lands second sees "already
// not-live" and no-ops.
void OnPyramidGather(const coop::net::PyramidGatherPayload& payload);

// HOST pose augmentation (auxYaw, called by world_actor_sync::TickPoseStream per pyramid
// entry, game thread): read the actor's VISIBLE heading -- the movementVector
// ArrowComponent's world yaw, since the actor root never yaws and the AnimBP orients the
// body off the component. Returns false on an offset miss, and the caller falls back to the
// actor yaw.
bool ReadHostHeadingYaw(void* actor, float& outYaw);

// CLIENT facing drive (the auxYaw consumer): write `yaw` to the pyramid mirror's BOTH heading
// ArrowComponents -- the exact state the host's Turning step maintains. Called by
// world_actor_sync's client drive after each pose apply for a piramid2_C mirror.
void ApplyMirrorHeadingYaw(void* actor, float yaw);

// HOST pose augmentation (auxVec): read the actor's `relLook` -- the head and searchlight's
// idle look TARGET in the relative frame, natively re-rolled at 1 Hz by the random
// changeLook timer. Returns false on an offset miss; the caller then streams
// zeros and the client keeps its last target.
bool ReadHostRelLook(void* actor, float& outX, float& outY, float& outZ);

// CLIENT head drive (the auxVec consumer): write the streamed relLook onto the pyramid
// mirror; its ALIVE native tick then eases the lookat component toward it (VInterpTo speed
// 1.0 -- the same playout the host runs). The mirror's own changeLook re-roll is refused at
// the gate, so this is the only writer. relLook is a plain BP var (the native writer is a
// simple assignment -- no setter side effects), so a raw write is the faithful mirror.
void ApplyMirrorRelLook(void* actor, float x, float y, float z);

// HOST pose augmentation (auxTargetEid): the live wispTarget's npc-lane eid, 0 for none. Cached
// per target change, so it is callable at the 60 Hz pose stream. It exists
// because during the walk-to-wisp phase the host head runs the tick's CHASE branch, on the
// world location of wispTarget, while relLook keeps re-rolling ignored: the mirror needs the
// IDENTITY, not the idle vector, to run the same branch.
uint32_t ReadHostWispTargetEid(void* actor);

// CLIENT target drive (the auxTargetEid consumer): resolve the eid via the npc mirror table
// and set/clear the mirror's wispTarget so its ALIVE native tick picks the same look-at
// branch as the host (chase converges on the mirrored wisp; 0 falls back to relLook idle).
// Never touches the field while the mirror is `gathering` (the gather choreography owns it).
void ApplyMirrorWispTarget(void* actor, uint32_t wispEid);

// [dev] What the pyramid drill (coop/dev/pyramid_drill) reads, this session's counts: the bodies a client
// refused; the host's gathers its watch saw, and the ones it relayed; the relays a client received; whether
// a received gather still waits in bind_wait for a mirror's bind (`pending`), and the pyramid the commit ran
// on. Game thread.
//
// The commit's facts, of the gather's one application on this client: `applied` once the commit was entered, `called` when
// its graph call was made; `gatheringNow` and `notWalking` and `wispGathered` as read right after it. A received gather that
// is neither applied nor pending was dropped or refused.
struct EntryReads {
    bool applied;
    bool called;
    bool gatheringNow;
    bool notWalking;
    bool wispGathered;
};
struct DrillReads {
    unsigned long long refused;
    int gatherSeen;
    int relayed;
    int arrived;
    bool pending;
    uint32_t entryPyramidEid;
    EntryReads entry;
};
DrillReads ReadForDrill();

// [dev] The pyramid mirror of `pyramidEid` has its `gathering` latch up now (false when no live mirror stands). The drill's
// later reads of the commit: the latch on a later tick, and its falling before the montage's begin notify.
bool MirrorGathering(uint32_t pyramidEid);

// [dev] The brain's row `i` (< kBrainRowCount), for the drill's own watch on a body, whose POST fires only
// for a body that ran.
const ue_wrap::facts::Function& BrainRow(size_t i);

// [dev] Every watch this process asked for is live: the brain's four (not asked for under the red arm) and the
// wisp's gather. The drill starts only once the gate can refuse. Game thread.
bool WatchesLive();

}  // namespace coop::piramid_sync
