// coop/props/remote_prop.h -- the receiver-side held-prop driver, RemotePlayer's shape for
// physics-prop grab replication: on the first pose of a new hold the local prop is looked up
// by key string, woken and unfrozen as the holder's grab did, its mesh stops simulating so
// physics leaves it alone, and the pointer is cached for the hold; each later pose is
// slid to, two pose intervals behind (coop/props/active_drive.h);
// a release (or a pose gap over half a second, an implicit release) re-enables simulation,
// applies the launch velocity and clears the cache. The MTA-style ownership transfer: the
// sender is authoritative for the held prop and the receiver displays it kinematically; on
// release the prop's physics resumes on every peer independently, from the same world state,
// since the prop's content-driven properties are identical cross-peer.

#pragma once

#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::remote_prop {

// Called every game-thread tick from the pump. Drains the latest pose snapshot from the
// session and applies it to the local prop (a lookup by key on first arrival, transform
// writes after), and handles the timeout-implicit release when the stream stops. Idempotent;
// runs only while the session is connected.
void Tick(coop::net::Session& session);

// A frame without a session tick (coop/session/frame_step): every slot's drive slides on. A drive at rest, of a dead
// actor or whose mesh simulates is left alone, as by the tick's own slide; the tick parks a simulating copy again and
// writes it back. Game thread.
void StepDrives();

// Handle an incoming reliable release: the receiver closes the hold it names and, unless another
// owner moves the prop now (this peer's own grab, another slot's drive, the host's driven-prop
// channel), converges the copy's frozen and sleep to the holder's at the edge, puts it at the
// holder's transform at the edge (a stuck wall-attachable stays where its stick put it),
// re-enables simulation and applies the launch velocity unless it ended frozen, and fires the
// prop's own thrown event when the release carries a throw sequence (its holder's game ran throwShit), so a passive drop stays
// silent and a real throw plays the game's own sound and trail. Clears the cached pointer, so the
// next pose re-resolves. `senderSlot` is the sender's slot from the reliable header, which
// identifies which slot's drive to clear (a scan by key returned the first match and could clear
// the wrong slot when two slots briefly held a prop with the same key). `localPlayer` gives the
// thrown event a non-null player; the game's throw statistics credit the local player, a minor
// inaccuracy for the natural effects. `replayed` is a release the bracket kept for a waiting spawn: it was counted
// when it arrived.
void OnRelease(int senderSlot, const coop::net::PropReleasePayload& payload, void* localPlayer, bool replayed = false);

// [dev] A function told, on the host, when a client's release has been matched to its prop and before the host's copy is
// written: the prop's element id and the sender's slot. A drill judges in it where it polled a hand. One pointer, null by
// default; a null clears it. Game thread.
using ReleaseListener = void (*)(uint32_t eid, uint8_t slot);
void SetReleaseListener(ReleaseListener fn);

// A prop element's copy bound here, and a destroy's end of one, told to the lane that holds a row waiting for it. One
// pair, set at that lane's install. Game thread.
using ElementBoundFn = void (*)(uint32_t eid, void* actor);
using ElementEndedFn = void (*)(uint32_t eid);
void SetElementListener(ElementBoundFn bound, ElementEndedFn ended);

// Close hold `holdGen` of the peer in `slot` (PropPoseSnapshot::holdGen): a pose of it that
// arrives later is the tail of an ended stream and starts no drive. The release closes its own
// hold, the stick lane the hold its stick ended, a slot's insert the hold on the drive it took,
// and each pose of a newer hold the one before it. An older generation than the slot's last
// closed one, 0, or a slot out of range changes nothing. Game thread.
void CloseHold(int slot, uint16_t holdGen);

// An incoming spawn (a peer dropped an inventory item into the world) is handled in
// remote_prop_spawn; this header keeps the accessors the spawn receiver calls back into for
// drive-state queries and mirror registration.

// A read-only predicate over the drive cache: true if any peer slot is kinematically driving
// `actor` through the pose stream. The spawn receiver uses it to skip transform convergence
// on held props; otherwise the convergence write would stomp the active pose stream for one
// frame, a visible pop.
bool IsActorUnderAnyDrive(void* actor);

// The drive of `slot` ends because the host files its prop (a put by overlap, container_act_host_overlap): the copy
// simulates again and the drive clears, as an implicit release does, so the container's body finds a simulating body.
// A no-op for a slot with no drive. Game thread.
void EndDriveForPut(int slot);

// The hold generation of `slot`'s drive, 0 when it has none: a new hold is a new generation. Game thread.
uint16_t HoldGenOf(int slot);

// True while this peer, not the wire, moves `actor`: a peer's drive targets it, the host's driven-prop
// channel holds it parked, or the LOCAL player has it in its hands. The holder is the authority while
// it holds, so a write that comes from elsewhere (an unstick's pose, a saved record's state) waits.
// Game thread.
bool IsOwnedHere(void* actor);

// A drive on `actor` belonging to a slot other than `slot` (-1 excludes none). Game thread.
bool IsActorDrivenByOtherThan(void* actor, int slot);

// The slot other than `except` whose drive moves `actor`, the lowest when two do, or -1 (`except` -1
// excludes none). Game thread.
int DrivingSlotOf(void* actor, int except = -1);

// Whether the drive of `slot` itself moves `actor` (the question DrivingSlotOf cannot answer when two slots drive one).
// Game thread.
bool IsDrivenBy(void* actor, int slot);

// Whether `slot` carries, by its grab's drive here, a prop of the class named `base` or of one that descends from it: a
// heavy prop (a big gas can) goes no hotbar hand and is carried by the grab alone, so a host judging what a client pours
// with asks this beside hand_item::HeldClassIsA. Game thread only.
bool CarriesClassA(int slot, const wchar_t* base);

// The actor the drive of `slot` moves, slot-validated, or null when it has none. Game thread.
void* DrivenActorOf(int slot);

// The prop `slot` carries, when it is of the class named `base` or below (CarriesClassA's question), else null: the host
// reads what the carried can can hold from it. Game thread only.
void* CarriedActorOfClassA(int slot, const wchar_t* base);

// The host refused hold `holdGen` of the peer in `slot` (coop/props/prop_hold_claim): the hold
// closes, its release moves nothing, and its drive ends if one started. A copy that no other drive
// moves goes back to physics where that drive left it, whether or not this peer's player holds it (a
// grab needs a simulating body). A generation of 0 or a slot out of range changes nothing. Game thread.
void RefuseHold(int slot, uint16_t holdGen);

// Register a wire-received prop mirror Element at `eid` bound to `actor`. Idempotent for
// duplicate eids (a silent no-op); skips an eid of 0 (an unminted sender) and the invalid id.
// The register-mirror pattern: allocate, insert under the manager mutex, register, roll back
// on failure. `senderSlot` is the originating peer slot from the reliable header, tagged onto
// the mirror so a per-slot disconnect drains exactly that peer's mirrors; -1 if unknown.
// `rebindInPlace`, the morph sites only: when the eid already exists bound to a different
// live actor the default rejects the duplicate, since a different live actor keeps the eid;
// the bind-model morph re-skins one eid across pile, clump and pile (one actor at a time, the
// old destroyed right after), so a morph rebind must re-point the existing mirror Element
// onto the new rendering instead. Only for mirror eids; a host's own local element rebinds
// through the element tracker, which also fixes the forward map.
void RegisterPropMirror(coop::element::ElementId eid,
                        void* actor,
                        const std::wstring& key,
                        const std::wstring& cls,
                        int senderSlot,
                        bool rebindInPlace = false);

// Drops the mirror row of `eid` (no-op for 0 or an unknown eid) and forgets a kerfur prop mirror. Game thread.
void UnregisterPropMirror(coop::element::ElementId eid);

// The reverse lookup of the wire eid bound to `actor` in the prop mirror manager, or the
// invalid id. The element tracker's forward map is the constant-time path for owned props;
// this is the mirror-side resolver (a client grabbing a host-owned chipPile), a linear
// snapshot walk reached only on the rare grab edge after the forward map missed. Game thread
// only, since the snapshot takes the manager lock. `wireMirrorOnly`, the identity-steal gate:
// the prop manager is the one manager that mixes locally allocated elements (every keyed
// interactable enters at the census walk) with wire mirrors. The default matches either
// kind; true matches only a wire-mirror row, for the caller that must distinguish an
// established cross-peer identity from a save-loaded local awaiting adjudication (the spawn
// receiver's fuzzy steal gate).
coop::element::ElementId ResolveMirrorEidByActor(void* actor, bool wireMirrorOnly = false);

// Extract the string from a wire key. Shared by the drive (the slot lookup, the release, the
// destroy) and the spawn receiver.
std::wstring KeyToWString(const coop::net::WireKey& k);

// A Prop element id to its live actor, or null: the registry's O(1) row, liveness by the cached
// object-array index. The clump is identified this way, its key never sticks; the driven-prop
// receiver resolves by it first, since a joiner's keyed copy adopts the host's eid at the bind.
// An eid of another element type resolves to null. Game thread.
void* ResolveLiveActorByEid(uint32_t eid);

// Force-release: called at disconnect or a level unload to put any cached prop back into its
// normal physics state. Safe when not holding.
void ForceRelease();

// The per-slot variant for a partial disconnect, one peer dropping mid-session while others
// stay: without it that peer's held prop stays kinematically frozen on the remaining peers,
// with no poses to move it and no release to re-enable physics. Safe when the slot has no
// drive.
void OnDisconnectForSlot(int peerSlot);

// Handle an incoming destroy. Resolves the key to a local actor, marks it as an incoming
// destroy so the destroy observer does not echo, and destroys it. Returns silently if no
// local actor carries the key (the prop never replicated to us, or was already destroyed).
// `localPlayer` is for the cross-peer destroy of a held prop: when a client eats food the host
// is holding, the host must release its physics handle before the destroy, or the handle's
// tick reads the grabbed component as a dangling pointer next frame and physics dereferences
// a freed body; the release is gated on the player's grabbing actor being this actor, so it
// no-ops in the common case. `senderSlot` is the peer whose destroy it is.
// The element that ended here, when the payload named none and its key found one; else kInvalidId. On the host that is a
// placed prop the sender ended before its element reached them: they are still to be told (event_dispatch_prop_life).
coop::element::ElementId OnDestroy(const coop::net::PropDestroyPayload& payload, void* localPlayer, int senderSlot);

// A lane that must know what a peer's destroy took hears it here, as this peer applies it: the
// sender's slot and the local actor, after the actor resolves and before it is destroyed. The
// deferred re-apply below carries no sender, and is not heard (coop/world/power_upgrade: a
// client's spent upgrade). Registered once; game thread.
using DestroyHeardFn = void (*)(int senderSlot, void* actor);
void AddDestroyListener(DestroyHeardFn fn);

// The deferred re-apply of a destroy that arrived before its target loaded, the
// destroy-before-load race. Called only by the drain-edge order owner at the quiescence sweep,
// after the bind, so an out-of-order destroy reconciles instead of leaking a duplicate.
// Resolves the local player itself. Applied: the now-loaded actor was destroyed (erase from the
// pending queue). NotFound: still not loaded (an attempt spent). NotYet: the prop key index cannot
// answer yet, which spends no attempt within the queue's own bound for it. Never re-arms. Game thread.
enum class DestroyApply : uint8_t { Applied, NotFound, NotYet };
DestroyApply TryApplyDestroy(const coop::net::PropDestroyPayload& payload);

// The host's destroy of a prop it judged for `senderSlot` (a granted take or use of `family`): no defer, the sender's slot to
// the destroy listeners. Applied when the eid resolved and the destroy was dispatched; it does not prove the actor died
// (a failed K2_DestroyActor still answers Applied), so the caller holds a CachedObjRef taken before and tests it
// after, as the remover's judge does. Every judged destroy whose eid names a live actor announces itself to the
// subscribers below, in a pair. Game thread.
DestroyApply DestroyJudged(const coop::net::PropDestroyPayload& payload, int senderSlot, coop::net::PropActFamily family);

// The prop a judged destroy is to end, as the destroy names it, and the actor the name was read from, both taken while the
// prop is whole. A caller that names the prop by its eid alone leaves no key for a same-key sibling to answer to.
struct JudgedEnding {
    coop::net::PropDestroyPayload payload{};
    ue_wrap::CachedObjRef prop;
};

// Name `prop` by its key and its eid. Read before anything of the act touches it.
JudgedEnding ReadEnding(void* prop);

// The host ends a prop that `senderSlot`'s act of `family` ended (a granted take or use, a saw's cut, a sale): the judged
// destroy, or, when the act's own game call already ended the actor, its row drained. Once the actor is dead its destroy goes
// to every peer but `skipSlot` (-1: none, so the asker's copy ends too); the destroy seam stays quiet for a judged
// destroy, so the send is made here. False when the prop still stands, and nothing is sent. Game thread, host.
bool EndJudged(coop::net::Session& session, const JudgedEnding& ending, int senderSlot, coop::net::PropActFamily family,
               int skipSlot = -1);

// A consumer of the host's judged destroys. Called on the game thread, twice for one destroy: Before, with the actor live and
// `key` its key string (empty when the actor has none); After, with `actor` null, the same `key`, and `destroyed` whether the
// actor died (false: the actor stands after the call, whether the destroy was dispatched and failed or was not dispatched
// at all, which only DestroyJudged's own answer tells apart). A destroy whose eid names no live actor announces
// nothing. The announce carries what is true at that point and no policy. The list is
// called in registration order; a subscriber is added once at install and never
// removed, and a second Subscribe of the same function is a no-op. A subscriber only reads: it must not subscribe or
// unsubscribe inside a call, and must not destroy, spawn or call DestroyJudged. False only for a null function.
enum class JudgedPhase : uint8_t { Before, After };
using JudgedDestroyFn = void (*)(int slot, coop::net::PropActFamily family, coop::element::ElementId eid, void* actor,
                                 const std::wstring& key, bool destroyed, JudgedPhase phase);
bool SubscribeJudgedDestroy(JudgedDestroyFn fn);

// Clear every slot's kinematic-drive cache entry for `actor`, so nothing drives a destroyed
// actor next tick. The adoption sweep destroys actors through the same teardown contract, one
// implementation. Game thread only; a no-op for null.
void ClearAnyDriveFor(void* actor);

// The hold a slot's drive of `actor` belongs to ends here, closed, and its drive clears with no
// physics touch: something took the prop out of the holder's hand (a drive slot's insert), so a pose
// of that hold still in flight must not pull it back. Game thread; a no-op when nothing drives it.
void EndAnyHoldOn(void* actor);

// Handle an incoming convert, the bind-model pile morph: the re-skin of eid E in place (the
// old and new eids equal). Resolves this peer's current rendering of E (a pile or a clump),
// spawns the new rendering bound to the same E at the payload transform (to-clump: a
// kinematic clump the held-pose stream drives; to-pile: a settled, grabbable pile), rebinds E
// onto it (a local element through the tracker, a mirror through the in-place rebind), then
// echo-destroys the old rendering: spawn, rebind, then destroy, so E never resolves to a dead
// actor. Idempotent: a convert whose target rendering already matches (an echo, or a
// grab-race loser's convert) is a no-op. A convert it cannot apply says why in the
// log. Only the host sends a convert, so only a client applies one: a client's copy is refused at the
// host's receive edge (client_authorship.h). Game thread only.
void OnConvert(const coop::net::PropConvertPayload& payload, int senderSlot);

// The echo-suppressed local destroy of an actor we own a copy of: the incoming-destroy mark
// makes our destroy observer skip the re-broadcast. Used by ForceRelease to tear down a
// null-mesh clump mirror at teardown. Game thread only; a no-op for null or dead.
void ConsumeLocalActor(void* actor);

// On a client, before the mod destroys a copy of a thing the host ends: what its game body must be told, or it answers
// the end with a new thing of this peer's own (the drone's sack, ue_wrap/devices/drone). Every path by which the mod ends
// a client's copy runs it: here and prop_lifecycle::DestroyLocalProp. Game thread.
void EndingClientCopy(void* actor);

namespace dev {   // called only from src/coop/dev/ (the act drills); compiled always, inert unless called
// From now, count the PropDestroy messages from `slot` that name `a` or `b` (b may be kInvalidId), each eid on
// its own, from zero. A message with eid 0 counts for the eid whose actor's key, read here at arm time, it
// carries (a destroy sent by key alone); an eid with no live actor or no key counts by eid only. One watch
// at a time; a second call replaces it. ForceRelease clears it.
void WatchWireDestroys(int slot, coop::element::ElementId a, coop::element::ElementId b);
// The PropDestroy messages the watch counted for `eid`: the count for `a` or `b`, 0 for any other eid.
uint32_t WireDestroysNaming(coop::element::ElementId eid);
// The PropRelease messages received this session that carried a throw sequence, and the throw swings played for them.
uint32_t ThrowReleasesReceived();
uint32_t ThrowWhooshesPlayed();
// The throw releases whose velocity this peer applied to a simulating copy, and the speed in cm/s of the latest.
uint32_t ReleaseLaunchesApplied();
float LastReleaseLaunch();
}  // namespace dev

}  // namespace coop::remote_prop
