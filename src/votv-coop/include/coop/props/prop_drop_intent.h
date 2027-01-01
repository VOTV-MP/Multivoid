// coop/props/prop_drop_intent.h -- the CLIENT-place to HOST-authoritative keyed-prop DROP INTENT
// lane.
//
// ONE concept: a CLIENT placing a keyed world prop it had PICKED UP (hold-R place). Prop sync is
// host-authoritative, so a client's own fresh Aprop_C spawn is skipped in prop_lifecycle and a
// client-placed rock would be INVISIBLE to the host. The answer is the pattern chipPiles already
// use: the CLIENT sends an INTENT and the HOST is the sole authority. This is the DROP half -- the
// grab half already works, the hold-R pickup DESTROY crossing the bidirectional destroy-seam.
//
// WHY Tick sends a tick LATE: the place ALSO destroys the in-hand display husk, and if that crosses
// as DESTROY(key) the reliable channel delivers it BEFORE the intent, so the host processes it
// against a rock it no longer has and only then spawns from the intent, and the spawn survives.
// The same late tick reads the actor's root velocity into the intent (a thrown prop has flown a
// tick or more by then, so the sample is of that moment) and the throw sequence prop_throw minted
// for it, 0 for a place.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "coop/net/protocol.h"

namespace coop::net { class Session; }

namespace coop::prop_drop_intent {

// Install the CLIENT FinishSpawn post-hook (chains after host_spawn_watcher's on the same
// FinishSpawningActor UFunction). Idempotent + retry-throttled while the UFunction is unresolved.
// Game thread. Safe to call every subsystem-install tick.
void Install(coop::net::Session* session);

// CLIENT: whether a drop made now would not cross: this lane sends nothing while the world loads or is reconciled after
// a load. A caller that would let an item go asks first. Game thread.
bool DropWouldBeSuppressed();

// Per-net-pump-tick drain (CLIENT): for each pending place spawn whose Key is now restored AND
// parked, author a PropDropIntent{className,key,propName,transform,scale,physFlags} to the host and
// unpark. The Key only becomes readable a tick after the spawn, once loadData has restored it. Game
// thread. No-op on the host, or on empty pending.
void Tick(coop::net::Session* session);

// CLIENT: how far a place or player spawn of this client's has got toward the host's answer: Queued while it waits here
// for the drain, Sent once its drop intent went out and until it has an element id. None for any other actor, for a fresh
// birth once it is sent, and on the host. Game thread.
enum class ThrowState { None, Queued, Sent };
ThrowState StateOf(void* actor);

// Called from prop_lifecycle::DestroySeamBody right AFTER a CLIENT's own keyed-prop DESTROY broadcast, or after the
// destroy of a granted take's replay (which broadcasts nothing; its commit follows on the Default lane), or after the
// destroy of the local hand-view actor (also not broadcast; the drop that follows authors from it): park the key
// so a later same-key place authors a host-authoritative drop intent, and only then.
// The park is the SAFETY INVARIANT -- the host destroys its copy before the drop intent can arrive, so the
// later re-spawn authors exactly ONE host prop and there is no dup. Game thread. Bounded FIFO set.
void NoteClientKeyedDestroy(const std::wstring& key);

// HOST handler for a received PropDropIntent: spawn the authoritative Aprop_C by Key at the
// transform, NOT echo-suppressed, so the host's own FinishSpawn watcher expresses it and broadcasts
// PropSpawn to every peer. The placing client adopts its own untracked local rock by Key, through the
// prop key index, which holds every live keyed prop, tracked or not. Dup-guarded: skipped if the host
// already has the Key live.
// Game thread.
void OnPropDropIntent(coop::net::Session& session, const coop::net::PropDropIntentPayload& p,
                      uint8_t senderSlot);

// A consumer of the births the host accepted. Called on the game thread, after the host spawned the prop of an accepted
// intent (the sender's bounds passed, no copy of the key stood live, the spawn returned an actor), with that slot, where the
// birth came from, its key and class, and the live actor, which has no element id yet (the spawn watcher binds it a tick
// later), so a subscriber keys by `key`. DropIntent covers every PropDropIntent the host takes: a held item let go, a
// player-spawn (the spawn menu, the tool gun, a pry) and a notebook sheet; the wire carries nothing that tells them apart, so a
// consumer filters by the keys it owns. ReelEject is a ReelEjectIntent's birth (a reel, a module, a drive, a disc or a server
// upgrade). A refusal and a spawn that returned no actor announce nothing. The list is
// called in registration order; a subscriber is added once at install and never removed, and a second Subscribe of the same
// function is a no-op. A subscriber only reads: it must not subscribe or unsubscribe inside a call, and must not destroy the
// actor or call back into this lane. False only for a null function.
enum class BirthSource : uint8_t { DropIntent, ReelEject };
using BirthAcceptedFn = void (*)(uint8_t slot, BirthSource source, const std::wstring& key, const std::wstring& cls,
                                 void* actor);
bool SubscribeBirthAccepted(BirthAcceptedFn fn);

// HOST handler for ReliableKind::ReelEjectIntent -- a CLIENT's device eject birthed a prop that a
// client Aprop_C spawn never broadcasts, so the host authors it through the SAME HostSpawnPlacedProp
// path. CLASS-WHITELISTED to a few lineages, not a general client-spawn door: the reel (caddy and
// reelbox), a module no panel takes, the drive, the floppy disc and a server upgrade. The kind's name
// predates the others and now understates it; the receiver gate and the client's own fresh-birth gate
// name the same ones. The kSleep flag makes the host copy spawn inert until the client's held-prop pose
// stream drives it, and the birth adds it for those born INTO A HAND. A disc is dropped at its
// device's mouth with nobody holding it, so the birth does not add it and the disc falls on the
// host -- unless the prop's own physics already reads asleep, which the transform block above
// reports for any prop and is the truer answer. The prop's own state follows on PropSaveDataIntent
// in the same FIFO.
void OnReelEjectIntent(coop::net::Session& session, const coop::net::PropDropIntentPayload& p,
                       uint8_t senderSlot);

// Session teardown -- clear the park set + pending. Game thread.
void Reset();

namespace dev {   // called only from src/coop/dev/ (the census and bury drills); inert unless called
// The actor of the most recent place spawn the client's FinishSpawn hook enqueued while the census row is armed (the
// world actor a throw spawned), or null when none or it is gone. Game thread.
void* LastClientPlaceSpawn();
// HOST: the throw spawns (a drop intent carrying a throw sequence) made since the session began, and the speed in cm/s the
// latest gave its copy (0 when it wrote none). A throw arm takes the count at its arm line and reads the speed after it.
uint32_t LaunchesApplied();
float LastAppliedLaunch();
// CLIENT: the PropDropIntent messages the session accepted for sending (not the reel eject's; a refused send is not
// counted). A drill that acts through the game's own drop waits on it rising before it says its done line, which then
// rides the lane behind the intent.
uint32_t IntentsSent();
// CLIENT: told of each prop this client authors a birth or a drop for (the intent the drain sends), with its actor. The bury
// drill's dig_reveal red reads it: a reveal's loot of a fresh-birth class is authored here and echoed back, and the echo's bind would
// otherwise read as a prop the host sent. Null by default.
using AuthoredFn = void (*)(void* actor);
void SetAuthoredObserver(AuthoredFn fn);
}  // namespace dev

}  // namespace coop::prop_drop_intent
