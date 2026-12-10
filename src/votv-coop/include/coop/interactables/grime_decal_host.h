// coop/interactables/grime_decal_host.h -- every grime decal of the host's world is an element of its own (ElementType::Decal).
//
// Decals stand up to six to a place on the rig's save (the measured peak, client_sponge) at different values (a sponge lowers
// every decal in its sphere, each by its own class's strength), so neither a place nor a value tells one from another. The host
// gives each decal a host-range element id when it first indexes it, and every change on the wire names that id
// (grime_decal_wire, GrimeChange): MTA's server hands every element an id as it is made
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CElementIDs.cpp:23), and its client learns it from the create
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723, Packet_EntityAdd).
// Divergence: a client here binds the id to the decal of its own world at the same class and place, taking the one turned the
// same way, instead of creating one (see grime_decal_client.h for why).
//
// The record: the actor, its class hash, its place (the location's float bits), its orientation quantized at the mint, and `sent`,
// the last value told to peers. A per-eid generation byte rises at every mint of the eid. The game's destroy of the decal, or a
// stream-out of its level, ends the element through one funnel: kEnd goes to the slots that hold its bind, and the id is freed.
// Who holds a bind, and the join's drain, are grime_decal_drain's. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/element/element.h"
#include "coop/interactables/grime_sync.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::grime_decal_host {

using coop::element::ElementId;

// Stores the session pointer. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Every net-pump tick: subscribes the end funnel until it takes, forgets the elements of another world, and runs the drain.
// HOST only. Game thread.
void Tick();

// A scan-hub pass completed (HOST, after the save-replay guard): every decal it found that has no element is minted, from the
// place the hub's slice read, and its bind goes out; a decal the spill lane holds for its Broadcast is minted quietly, as a leaf
// is, and its bind goes behind its word. Game thread.
void OnPass(const std::vector<coop::grime_sync::FoundDecal>& found, bool isFull);

// A decal spawned: its element is made now, so its end is told however soon it comes, and announced when its word is sent
// (OnBirthWordSent). Game thread.
void MintQuiet(void* decal);

// A spill word for `decal` was just sent: its element is made if it has none, and announced (a bind to every live slot,
// the id queued for every draining one). Game thread.
void OnBirthWordSent(void* decal);

// The decal elements the host holds now. Game thread.
size_t Held();

// The save replay begins: every element is retired without an end (the replay's destroys are no wipe). The count retired.
size_t OnReplayBegin();

// A lowering verb took `decal` to `process`: when it fell below what the peers were last told by more than the epsilon, the
// fall is sent for that one element. Game thread.
void OnFall(void* decal, float process);


// The element of `actor`, or kInvalidId; whether the host holds an element of that id; its live actor (null once it ended);
// its generation; the process its actor holds now. Game thread.
ElementId EidOf(void* actor);
bool Has(ElementId eid);
void* ActorOf(ElementId eid);
uint8_t GenOf(ElementId eid);
bool ValueOf(ElementId eid, float& out);

// The judge's grants: the decal falls to `value` and the holders of its bind are told; or it is destroyed, and its end tells
// them. The answer to a refused ask goes to the asker alone, when it holds the bind. Game thread.
void GrantFall(ElementId eid, float value);
void GrantEnd(ElementId eid);
void AnswerAsker(int slot, ElementId eid, float hostValue);

// The drain's read: the bind row of an element, its value read now (`sent` when the actor does not read) and recorded as
// `sent`; false when the element is gone or not announced yet. Game thread.
bool FillBind(ElementId eid, coop::net::DecalBindPayload& out);

// The ids of every announced element, ascending (a joiner's queue), and the decals the last passes could not give an element.
void AnnouncedIds(std::vector<uint16_t>& out);
size_t Unminted();

}  // namespace coop::grime_decal_host
