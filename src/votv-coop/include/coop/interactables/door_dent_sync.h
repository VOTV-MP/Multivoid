// coop/interactables/door_dent_sync.h -- a base door's dent is the host's rest pose, held to the copy's rest.
//
// door_C::addDamage pushes each leaf part of the way open, by the damage, and opens the door only once they have gone
// far enough; a client's copy ran no hit (the door verb lane runs it on the host), so a door an Ariral punched, or a
// player hit, stood shut there while the host's stood ajar (Ghezra/Multivoid issue 63). Every swing and the jam's
// shake end at a fixed pose and so erase a dent: a dent exists only on a door at rest. On DoorDentState:
//   HOST   -- after an addDamage that left the door at rest, sends its two leaves' relative locations when they moved;
//             a hit that started a swing sends none; the swing's end forgets the door's dent; the jam shake's end
//             sends the rest pose; to a joiner, every dent the door still holds, as it stands now.
//   CLIENT -- writes both leaves where the host's stand once its copy rests. A dent for a copy that swings, or a door
//             the door index does not hold yet, is held (one per door, the latest) and written at the copy's own rest
//             edge or at the door channel's indexed event; a DoorState received for the door after it erases the
//             held dent. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct DoorDentStatePayload;
}  // namespace coop::net

namespace coop::door_dent_sync {

void Install(coop::net::Session* session);
void Tick();

void OnState(const coop::net::DoorDentStatePayload& p);  // CLIENT

// CLIENT: a DoorState for the door under `key` was received (before the door channel defers or applies it); a dent
// held for that door is older than the swing it announces and goes.
void OnDoorStateReceived(const std::wstring& key);

// HOST: slot `slot`'s connect replay: every door sent, to it alone.
void SendJoinSnapshotForSlot(int slot);

// Dev counters (the door drill's dent arms read them): how many dents found no copy at rest since the session began,
// held or, under door_dent_pending_off, dropped; and how many dents are held now.
uint32_t HeldPendingCount();
uint32_t HeldNow();

void OnDisconnect();

}  // namespace coop::door_dent_sync
