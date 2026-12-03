// coop/props/prop_record_awaits.h -- the records the host still owes a dropper (coop/props/prop_save_data).
//
// Host side: a prop the host spawned from a client's intent has its author record in flight behind that intent, and
// until it lands this table says whose it is and until when. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::prop_record_awaits {

// The host spawned this prop FROM a client's intent, so the client's record for it is still in
// flight behind that intent. Until it lands, the host must not publish a record for this key: what
// it would publish is the class default it just spawned, and every peer -- the author included --
// would take that over the state the author actually has. `senderSlot` is who is owed. Cleared when
// the record LANDS here, at once or from the park once the actor is indexed (not at its arrival: a
// record that arrives first is parked, and the spawn drain publishes in that gap); when that peer
// goes; at teardown; or on a timeout -- an intent can be lost to a refused rate window or a
// malformed body, and a key nobody clears would silence this lane's publisher for that prop for the
// whole session, the join seed included. Its land publishes the record. A class the record lane does not
// carry (`prop_save_data::Covers`) is never owed one, so `actor` of such a class is not awaited at all.
void ExpectRecordFor(void* actor, const std::wstring& key, uint8_t senderSlot);

// Whether the host's wait for this key's author record names `senderSlot` and has not run out: the record that
// slot sends next for the key is the one its drop owes. Read-only; the wait is cleared by the record's land. A
// class gate on who may write its record asks it (coop/props/prop_record_gates). Host, game thread.
bool AwaitsRecordFrom(const std::wstring& key, uint8_t senderSlot);

// Whether the host still waits for any peer's author record for this key (ExpectRecordFor, not yet landed). A wait that has run
// out is dropped here, as the publishers drop it. A lane that sends the prop's own state asks it first: until the record lands the
// host's numbers are the class default's. Host, game thread.
bool StillAwaited(const std::wstring& key);

// A class gate refused the record `senderSlot` sent for this key: the refusal is final for it, so the wait ends and the lane that
// holds the key's own state back sends it. A wait that names another slot is left. Host, game thread.
void EndAwaitFrom(const std::wstring& key, uint8_t senderSlot);

// A wait for this key exists, expired or not (the host spawned it from an intent and no record has landed).
bool Awaited(const std::wstring& key);

// A record landed on this key: its wait ends. With `onlySlot` >= 0 only a wait that names that slot ends (a land that is not the
// awaited sender's leaves the wait to the one it names). True when a wait ended.
bool EndLanded(const std::wstring& key, int onlySlot);

// The session ended / a peer left: its waits go.
void OnDisconnect();
void OnPeerGone(uint8_t senderSlot);

namespace dev {   // the bucket drill reads this
// How many waits for an author record ran out in this process (StillAwaited's expiry). A refused record ends its wait at once, so a
// drill that expects the refusal reads this not moving.
uint32_t AwaitsExpired();
}  // namespace dev

}  // namespace coop::prop_record_awaits
