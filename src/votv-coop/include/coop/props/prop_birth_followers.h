// coop/props/prop_birth_followers.h -- what follows a birth the host accepted from a guest's intent (coop/props/prop_drop_intent):
// the drive lanes' notes, the thrower's mark, then the subscribed consumers. Host, game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { struct PropDropIntentPayload; }

namespace coop::prop_drop_intent {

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

namespace detail {

// The host spawned `actor` for `p`, the accepted intent of `senderSlot`.
void FollowAcceptedBirth(const coop::net::PropDropIntentPayload& p, uint8_t senderSlot, BirthSource source,
                         const std::wstring& key, const std::wstring& cls, void* actor);

}  // namespace detail
}  // namespace coop::prop_drop_intent
