// coop/player/hand_item.h -- the hotbar HAND-ITEM display axis.
//
// The item shown in a player's hand is NOT a world entity: VOTV's updateHold destroys and
// respawns a fresh local actor on every quick-slot switch. Riding the WORLD-prop pipeline
// (PropSpawn/PropPose/PropRelease) therefore produced a peer's held item updating late or never
// -- the host's pre-quiescence express gate suppressed every host hand item forever, the client
// dropped its 60 Hz keyed poses as unmatched, and every switch left physics-release litter and
// a fresh key/mirror churn.
//
// The model is MTA's: a ped's current weapon is PLAYER STATE attached to the ped locally on
// every machine, so the hand item is part of the player's EXPRESSION like skin and nick colour.
// The owner polls mainPlayer.holding_actor (Aprop_C only -- the trash clump/pile carry keeps its
// own lane) and broadcasts a small reliable HandItem{class, name, item} on change; every peer keeps a
// display-only mirror, held as the game holds its item (out of the world save, attached to the body).
// Nothing goes per-tick on the wire, and late join replays per-slot state. Game-thread only.

#pragma once

#include "coop/net/intent_bucket.h"
#include "coop/net/session.h"

#include <cstdint>
#include <string>

namespace coop::hand_item {

// The hand lane's budget: an application is a mirror destroyed and spawned on every peer and two sends. Twelve at
// once and four a second sit above the most an honest player sent in the archived logs (9 in a second, 32 in ten);
// past them the newest state lands within a quarter second.
inline constexpr coop::net::IntentBudget kHandBudget{12.0f, 4.0f};

// Owner side, per tick (from local_streams::Tick). `local` is the local mainPlayer; `holdingProp` is
// the local player's holding_actor IF it is a live Aprop_C descendant, else nullptr. Announces
// EDGE-INSTANT on change -- a quick-slot switch is one synchronous updateHold call, bytecode-proven,
// so a null IS the stow.
//
// At the hand edge, an ex-hand actor that SURVIVED the edge was RELEASED into the world (an
// R-drop or quick-slot place is not a spawn; the game re-uses the view actor), so it is expressed
// as a world prop right there through trash_collect_sync::EnsureHeldItemBroadcast. The R-pickup
// destroy side belongs to the K2_DestroyActor Func seam in prop_lifecycle.
void TickOwner(coop::net::Session& session, void* local, void* holdingProp);

// Owner side: the announce TickOwner would make for the hand item `holdingProp` this tick, made now and counted as no
// look at the hand (OwnHandLookSeq). A client about to send a request about the item it holds calls it first, so the
// hold is on the wire ahead of the request on the one ordered lane even when the item was picked up and used within
// one tick (local_streams.cpp calls TickOwner once a tick, after the use). A hold already announced makes none. Game
// thread only.
void AnnounceHeldNow(coop::net::Session& session, void* local, void* holdingProp);

// Receiver side, per tick (same site): lazily spawn/replace/destroy the display mirrors and take
// the newest hand pose off the wire, so a state arriving before the puppet exists (join) or a puppet
// respawn are absorbed without event ordering. A mirror has its spawn echo suppressed, is held
// (HoldCopy), is placed at its birth and then by PlaceMirrors onto the puppet's eye and
// synced view basis with the owner-measured view-relative transform: the native arms chain (socket weapon_R, camera-anchored through the arms_lag spring
// arm) is hidden and does not tick on a puppet, so the look has to be reproduced rather than
// inherited from the attach. A mirror that destroyed itself is not built again until the item or
// the puppet changes.
void TickMirrors();

// Puts every live, wanted mirror whose puppet is up on that puppet's view hold, from the hand pose
// last taken: nothing is built, taken down or read off the wire. Called after the puppets have
// moved (puppet_drive), so the item does not trail the body. Game thread only.
void PlaceMirrors();

// The one definition of a display: physics simulation off and collision off, so the copy never falls nor collides, and a
// container's copy takes no slot in this peer's save (container_inventory::SkipInit), so the item arrays of the peers do not
// part by one for each container a player holds. False when one of them did not take. Game thread only.
bool MakeDisplay(void* mirror);

// A hand mirror held as the game holds its item (mainPlayer.updateHold): a display, its ignoreSave on so no world save
// lists it, attached to `puppet`'s root (a null puppet attaches nothing). A class may ask for its attach parent a frame
// after its begin play and destroy itself without one, so the mirror's spawn calls it in the same call, and any write
// into a mirror that can turn physics back on, and so detach it (a record's loadData, which runs the item's init), calls
// it after the write. A step that fails is said once per mirror. Game thread only.
void HoldCopy(void* copy, void* puppet);

// The mirrors this peer built for `slot`'s hand, and how many of them destroyed themselves, since the process started.
// Read by the copy drill. Game thread only.
struct CopyTally {
    uint32_t built = 0;
    uint32_t destroyedThemselves = 0;
};
CopyTally CopiesFor(uint8_t slot);

// event_feed router entry. Parses (each string within the cap the sender writes to, with no control
// character), forgery-guards, and on the host applies a changed state (kept and re-sent) at the lane's
// pace, the newest kept past it (PayOwed); an unchanged state costs the parse and a compare. A hand
// item's class is a prop's, outside the two prop families the coop layer never puts on the wire, names
// compared without case: the host keeps and relays no class it resolves to anything else, and keeps a
// hand item under the engine's spelling; TickMirrors builds no mirror of one, which also judges a class
// the host could not resolve. Drops and refusals are logged at the first and each power of two per sender.
bool HandleHandItem(coop::net::Session& session,
                    const coop::net::Session::ReliableMessage& msg);

// Host -> a just-world-ready joiner: replay every slot's current hand state
// (subsystems::ConnectReplayForSlot; session = the one cached by TickOwner).
void ReplayPeerStatesToSlot(int slot);

// The axis boundary for the world-prop census: the LOCAL player's live hotbar hand actor (a
// fresh mainPlayer.holding_actor read, Aprop_C-gated), or nullptr. prop_census's seed walk
// skips this actor -- it is player expression, never a world entity, and adopting it makes the
// safety census express an incremental PropSpawn that lands on the peer as a frozen duplicate
// at the puppet. Fresh read rather than the announce latch: the census runs earlier in the pump
// tick than TickOwner, and updateHold can have respawned the actor in between.
void* LocalHandActor();

// Whether `actor` is the local player's hotbar hand actor (mainPlayer.holding_actor, Aprop_C-gated,
// the predicate LocalHandActor routes by). Pointer identity only, with no liveness check on `actor`:
// the destroy seam's pre hook asks it at the call's entry, while holding_actor still names the actor
// (the Blueprint nulls it only after the destroy). Game thread only.
bool IsLocalHandViewActor(void* actor);

// The FULL hand-axis boundary, ONE owner: true for the local hand actor AND for every live
// remote mirror. LocalHandActor above answers only for the local half, and a census that asks
// it alone adopts the mirrors. Callers: prop_drop_intent on both enqueue AND drain -- the
// drain-time re-check is load-bearing, because holding_actor is not yet written when
// FinishSpawn returns -- and rng_roll_census's channel exclusion. prop_census's seed walk takes
// the same set the cheaper way, hoisting CollectHandAxisActors once per walk. Game thread only.
bool IsHandAxisActor(void* actor);

// The live display mirror of `slot`'s hand item on this peer, or nullptr when that slot holds
// nothing, its mirror has not spawned yet, or `slot` is this peer's own. A verb of a remote
// player's hand item that this peer performs on that player's behalf -- the host running a
// client's broom stroke -- runs on it. Game thread only.
void* MirrorActorForSlot(uint8_t slot);

// The peer slot whose hand mirror `actor` is, or -1: none, and for this peer's own hand. Game thread only.
int SlotOfHandActor(void* actor);

// MirrorActorForSlot, with the mirror of what the hand holds now built in this call where the tick had not come to it yet, and
// placed in it: a verb asked in the same moment as the hold. Null where none can be built. Game thread only.
void* MirrorActorNow(uint8_t slot);

// Whether `slot`'s hand holds an item of the class named `cls`, as its owner last announced. A host
// asks it of a client's intent that only a held item can author (a keycard's swipe). Game thread
// only.
bool HeldClassIs(uint8_t slot, const wchar_t* cls);

// Whether `slot`'s hand holds an item of the class named `base` or of a class that descends from it: a gas can's big,
// mini and funny cans are prop_gascan_C to the game's own fuelling casts, and to a host that judges a pour by them. The
// held class is found loaded by its name and its parent chain walked. A host never loads a class a client names (the hand
// class resolves LookupOnly), so a held class this peer has not loaded -- one no world it holds ever had -- is only its own
// name, and is not a subclass of `base` here. Game thread only.
bool HeldClassIsA(uint8_t slot, const wchar_t* base);

// Whether the class named `name` is `base` or descends from it, by the same walk as HeldClassIsA: a class not loaded
// here is only its own name. Case-insensitive. Game thread only.
bool ClassNameIsA(const std::wstring& name, const wchar_t* base);
// Whether `slot` has a gas can (prop_gascan_C or a subclass) in its hand or carried by its grab, as a big can is: the one
// check of the host's judges of a client's pour (the woodchipper's, the ATV's, the portable generator's). The dev row
// gascan_exact_class asks the plain can in the hand alone, as the judges did before the subclasses and the carried can were
// taken. HeldClassIsA's limit holds: a hand's class this host never loaded is only its own name. Game thread only.
bool SenderHasGasCan(uint8_t slot);

// What the host holds of the gas can `slot` pours from, for the judges that share SenderHasGasCan. A can CARRIED by the grab is a
// prop the host has its own live copy of, so its `amount` is the host's fact and bounds a pour (true, `content` the amount;
// the copy trails a drain or a refill the client's own game made, until the prop lane's record follows). A can in the HAND is
// the holder's own and this answers false: its pour is paid from the host's count of its key (coop/items/item_contents), which
// the judges ask themselves. Game thread only.
bool CarriedGasCanContent(uint8_t slot, float& content);

// The carried can's host copy lowered by `amount` (not below zero), once a judge's target took that much of it. False when the
// slot carries no gas can, or holds it in the hand. Game thread only.
bool SpendCarriedGasCan(uint8_t slot, float amount);

// Whether this peer's own announce of a hand item of the class named `cls` has been queued, and the
// hand has not emptied or changed class since: true from the TickOwner statement that announces it. A
// client's launcher shot waits for it, so the host has the hand first on the one ordered lane. Game
// thread only.
bool OwnAnnounced(const wchar_t* cls);

// OwnAnnounced for the class named `base` or any class descending from it (ClassNameIsA): the rapid RPG fires through
// the plain RPG's body. Game thread only.
bool OwnAnnouncedA(const wchar_t* base);

// How many owner ticks have read this peer's hand: after each, OwnAnnounced says what the hand held at it. A held
// launcher shot that sees this move without its launcher announced will never see it. Game thread only.
uint32_t OwnHandLookSeq();

// Whether the class `slot`'s hand held last is the one named `cls`: the one it holds now or, since
// the hand emptied, the one it held before. A host asks it of a verb that takes the held item as it
// starts: a crowbar's pry, whose prying crowbar destroys the held one when it goes into the door, so
// the pry ends with an empty hand. Game thread only.
bool LastHeldClassIs(uint8_t slot, const wchar_t* cls);

// LastHeldClassIs for the class named `base` or any class descending from it (ClassNameIsA). Game thread only.
bool LastHeldClassIsA(uint8_t slot, const wchar_t* base);

// The class `slot`'s hand held last (LastHeldClassIs's), or empty when it never held one. Game thread only.
std::wstring LastHeldClass(uint8_t slot);

// The dev red of the held-subclass arms (config row held_class_exact, never set in play): the host's judges of the rocket
// shot, the pipe repair and the ATV repair ask the hand for the exact class, as before a subclass counted. Read once.
bool HeldClassExactForDrill();

// Host: how many hold announces (a state with an item in the hand) have been applied for `slot`'s occupant, and the holds
// an owed empty merged away (the same item taken up again); it moves on every identity change the owner announces, never
// on the pose stream. A verb that consumes the held item records the number it spent, and a later request counts the hold
// only when this is newer (hand_spend). Game thread only.
uint32_t HoldGeneration(uint8_t slot);
// Host: HoldGeneration without the merges: only the hold announces the lane applied, so it does not move when an owed empty merged
// away and the same item is taken up again. The key of a hold stays while this holds and goes when it moves. Game thread only.
uint32_t HoldIdentityGeneration(uint8_t slot);

// Host: a consumer of the hand states the lane applied. Called on the game thread, after the state is applied and re-sent,
// or when a state owed for the slot is withdrawn because it equals the one applied (HandStateOwed then reads false), with
// the slot it was for; it calls nothing of this lane back. A subscriber is added once at install and
// never removed, and a second Subscribe of the same function is a no-op. False only for a null function.
using HandAppliedFn = void (*)(uint8_t slot);
bool SubscribeHandApplied(HandAppliedFn fn);

// The item `slot`'s hand holds, as its owner last announced: the name its hold slot holds it under,
// the key the player's updateHold looks the game's item tables up by, or empty when it holds
// nothing. Game thread only.
std::wstring HeldItem(uint8_t slot);

// The class of the item `slot`'s hand holds, as its owner last announced (the class hand_spend::Spend is asked for), or
// empty when it holds nothing. Game thread only.
std::wstring HeldClass(uint8_t slot);

// The name of the item `slot`'s hand holds, as its owner last announced (the prop's own 'name'), or empty when it holds nothing or
// the name is unset. A host judges a carried record's name against it. Game thread only.
std::wstring HeldName(uint8_t slot);

// What `slot`'s hand holds at one moment, for a judge that decides later: the class, the name and the hold's
// number (HoldGeneration). An empty class is an empty hand. Game thread only.
struct HoldSeen {
    std::wstring cls, name;
    uint32_t gen = 0;
};
HoldSeen SeeHold(uint8_t slot);

// Host, each tick after the roster reconcile and before the drain (event_feed::Update): a client's newest hand state
// that arrived past its budget is applied once the budget allows it. Game thread only.
void PayOwed(coop::net::Session& session);

// Host: the state owed for `slot`, if any, applied now, ahead of its pacing token, which is charged as debt of at most a
// burst (coop/net/latest_wins.h) so the lane's average rate stays its budget. A request that rests on the hand it was
// sent from asks for it, since the owed state is the hold announced ahead of the request on the one ordered lane, and the
// emptied hand behind the request would merge it away. Past the debt nothing is applied. Game thread only.
void ApplyOwedNow(coop::net::Session& session, uint8_t slot);

// Whether `slot`'s hand holds anything, as the lane holds it. Game thread only.
bool HoldsItem(uint8_t slot);

// True while a received hand state of `slot` waits for its pacing token, not yet applied. Host, game thread.
bool HandStateOwed(uint8_t slot);

// Host: the hand states applied for `slot`'s occupant (kept and re-sent); cleared with the occupant.
// The hostile drill's keep_latest arm reads it. Game thread only.
uint32_t StatesApplied(int slot);

// Snapshot the current hand-axis actors (local hand + live remote mirrors)
// into out[]; returns the count (<= 1 + kMaxPeers). For per-walk hoisting.
size_t CollectHandAxisActors(void* out[], size_t cap);

// Session lifecycle.
void Reset();                          // destroy all mirrors + clear states
void OnSlotDisconnected(uint8_t slot); // destroy that slot's mirror + state

}  // namespace coop::hand_item
