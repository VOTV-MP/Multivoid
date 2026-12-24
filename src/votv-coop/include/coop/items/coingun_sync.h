// coop/items/coingun_sync.h -- the sell gun and its coins. baocoin_C derives from AActor, not
// Aprop_C, so no prop lane syncs a coin, and a client's own sale would credit a local balance the
// host's next broadcast erases. So a client's shot sells nothing on its machine: the script gate's
// PRE on lib_C::sellObject, inside the gun's shot, cancels the body with `sold` false, on which the
// gun mints nothing and destroys nothing, and asks the host (CoinGunSell: the prop by save key, eid
// as the keyless fallback, and a number). The host prices from its own copy, mints through the
// game's own prop_coingun_C::sell, ends the sold prop on every machine and answers with
// CoinGunResult; a sale it refuses leaves the prop where it stands. The coins are host-owned world
// actors mirrored by world_actor_sync, and a body tripping the host's coin credits the host, a
// client's puppet included. Game thread unless a function says otherwise.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::coingun_sync {

// Resolves and registers the watches and the collect interceptor and caches the session;
// idempotent with retries (the gun and coin classes load with the level). Every pump tick.
void Install(coop::net::Session* session);

// The consumption-guard sweep on the host (about 0.5 Hz, drops sold-set entries whose prop has died)
// and, on a client, the end of an ask no answer came to. Cheap when idle.
void Tick();

// Host ingest of CoinGunSell; a no-op elsewhere. A sender has a budget, spent before anything is looked
// up. Authorisation next: the named prop must be within the sender's reach, measured on the host's
// copy of the sender's puppet (the gun traces from the sender's camera; the prop's bounds and the
// pose-staleness budget widen it), fail closed with no live puppet (TooFarAway, and the seller is
// told). Consumption: the host ends the sold prop itself after `sell` (coop/props/host_prop_end).
// The residual: the reach anchors on the sender's own reported position, which ValidatePose admits
// with no delta-per-time check, so a peer teleporting its pose to each prop can still sell it; the
// closure is a movement validator on the pose lane, not a second gate here. The eid is range-checked
// in both bands; the key resolves through the index only, since a key this peer never indexed is not
// a prop the sender could have shot and a cold walk per hostile packet is what an attacker would buy.
// The sale runs on the coin gun in the sender's own hand, as the hand lane applied it: with none there the
// sale is refused. `senderSlot` names the peer to judge, log and answer.
void OnReliable(const uint8_t* payload, int len, uint8_t senderSlot);

// Client ingest of CoinGunResult: the awaited ask of its number ends, one feed line tells the seller the
// price the host used or why nothing was minted, and a sale plays the coin slot's sound and, for a mint
// of bronze coins alone worth 100 points or more, progresses the seller's achievement, as the game's sell
// does. From the host alone: the host's receive edge refuses a client's copy (client_authorship.h).
void OnReliableResult(const uint8_t* payload, int len);

// Host ingest of CoinCollect: a client pressed a mirror of one of our coins (its own press is cancelled), so the collect runs
// on the authoritative coin by dispatching its own actionOptionIndex, and the game's native credit
// and self-destroy follow. Checks the payload size, then fails closed on the element type and the
// actor's class. The eid is range-checked in the host band only: a baocoin_C is host-minted by
// construction, so no other band can name one, and without the gate the no-resolve branch's "the
// coin is already gone" would swallow a client-band eid or garbage as positive knowledge.
// Refusals are rate-latched. `localPlayer` is the host's own mainPlayer, the verb's `player`
// argument, which the credit block never reads; it never comes off the wire. Not null-guarded.
void OnCoinCollect(const uint8_t* payload, int len, uint8_t senderSlot, void* localPlayer);

// Session teardown: dumps the lane's counters, then drops every piece of world-scoped state (the
// sold set, the awaited asks, the cached gun). The resolved class, UFunction and CDO pointers
// are not world-scoped and stay.
void OnDisconnect();

// The client's sales as the lane has them, for a drill: the asks sent, the answers taken, the gun's "Cannot
// sell" rows muted, and the last answer. Game thread.
struct SaleSeen {
    uint32_t asked = 0, answered = 0, muted = 0;
    uint8_t lastCode = 0;   // CoinGunResultCode, 0 before any answer
    int32_t lastPoints = 0;
};
SaleSeen Sales();

// CLIENT, dev: the ask a shot at `prop` sends, with no shot (the coinsale drill's arm heldsale: a guest cannot aim at a
// prop the host holds). False when no ask was sent. Game thread.
bool AskSaleOf(void* prop);

// HOST, dev: ends the refusal of every sale that the row coinsale_refuse_all arms (the coinsale drill's second shot).
// Game thread.
void LiftSaleRefusal();

// The coin's birth value: baocoin_C's ReceiveBeginPlay picks the material from `points`, once
// (up to 10 bronze, 11 to 25 silver, 26 and above gold), and `sell` writes that int between
// BeginDeferredActorSpawnFromClass and FinishSpawningActor, so a mirror born at the CDO default
// of 5 rendered the wrong denomination, not a wrong tint. These three resolve off the coin's own
// class, which is resident whenever a coin is in hand.

// Whether a UClass is the coin: a pointer compare against the resolved class, a name compare
// before Install resolved it. Callers holding the UClass do not render its name (on the connect
// snapshot that cost one engine string per WorldActor element). Also the "carries a birth value"
// predicate for the WorldActor lane; when those stop being the same question, this changes.
bool IsCoinClass(void* cls);

// A live coin's `points`, or -1 when the property does not resolve, which callers report rather
// than use. Game thread.
int32_t ReadCoinPoints(void* coin);

// `points` onto a deferred-spawned mirror before FinishSpawningActor runs BeginPlay, the sequence
// `sell` performs; false if unresolvable. Valid only inside the deferred window. Game thread.
bool SeedCoinMirror(void* coin, int32_t points);

// The instrument: a coin's `points` and the material its BeginPlay painted, read off the component
// named `baocoin` (the bytecode names it at all three SetMaterial sites; the root is `Sphere`, the
// simulating body, and a reader aimed there returns null on both peers and agrees by construction). The
// material is independent evidence, painted by the game from the real value, so a bad read shows
// as a mismatch on one line. `material` is empty if the component or function does not resolve.
void DescribeCoin(void* coin, int32_t& outPoints, std::wstring& outMaterial);

}  // namespace coop::coingun_sync
