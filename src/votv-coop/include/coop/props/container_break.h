// coop/props/container_break.h -- what a client breaks, or saws, is judged by the host.
//
// A container's `broken` spills what it holds, then its physicsImpact component destroys it. A client's copy breaks only
// when the client authors it, and its spill would be its own births, which never reach the host, while its destroy does.
// So the damage gate (coop/props/prop_damage_gate) cancels a lethal impact or fire on a container the client authors and
// hands it here: the host breaks its own copy by the same lethal call, when the sender authors the container (a row of its
// own stands on it, or its held-pose stream moves it) and it is in reach of the sender's body (with a row of its own, as
// far as a syncer may stand, coop/props/prop_syncer_host); each sender has a budget and a queue of its own.
// A prop whose break is a blast (ue_wrap/world/explosion_source, BlastsWhenBroken) goes the same way, a client's own blast
// being dissolved, and so does a goose plush (prop_goose_C), for the hundred Rufus it bears: the host's, for every player.
// A hacksaw's cut (coop/props/hacksaw_cut) is asked before it completes, and the host makes it: with the asker alive, a saw
// in its applied hand and the prop there, within the saw's reach, the host does the whole completion on its own prop
// (coop/props/saw_cut_host) and answers Done (op 3) to the sender alone, whose saw then ends its cut. A refusal (op 2)
// carries its reason. A cut's answer that cannot be sent is owed to a later Tick, up to kOutboxCap a client, then dropped.
// Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::props::container_break {

// Makes the cut of `prop` (keyed `key`) that `slot`'s saw completed: zero, or the kContainerBreak* reason it is not made.
using CutFn = uint8_t (*)(coop::net::Session& session, int slot, void* prop, const std::wstring& key);

// Store the session and the host's maker of a judged cut (coop/props/saw_cut_host), handed in so that this lane judges a
// request without knowing what a cut does. Idempotent; called every load tick.
void Install(coop::net::Session* session, CutFn cut);

// HOST: whether `slot` authors `prop`: a row of its own stands on it (it threw it, or syncs it), or its held-pose stream
// moves it. Game thread.
bool Authors(void* prop, int slot);
// HOST: how far the thing broken may stand from the body of `slot`, whose break `prop` authors: as far as a syncer may
// stand when a row of the slot's own stands on the prop, however far it flew, else a throw's carry of the hand. Game thread.
float BreakReach(void* prop, int slot);

// CLIENT: whether `owner` is a container, a blasting prop or a goose plush this lane breaks on the host; when it is, the request is
// queued and the caller cancels the local call. `fire` names a fireDamage. Game thread.
bool RequestFromClient(void* owner, bool fire);

// CLIENT, from the saw's tick: the cut of the prop keyed `propKey` is asked of the host (the request waits in the
// client's bounded queue until its world is announced). `elementId` is the prop's on this client, 0 when it has none:
// the host takes the prop by it, and the key has to be that prop's. False when the queue is full: the caller answers
// the cut itself. Game thread.
bool RequestSaw(const std::wstring& propKey, uint32_t elementId);

// The requests this client has asked of the host since the session began (the drills read it).
uint32_t AskedCount();

// The host's "the cut is made" answers this client has had since the session began (the drills read it).
uint32_t DoneAnswerCount();

// The host's refusals this client has been answered since the session began: the event a drill's arm that expects a
// refusal reads (the drills read it).
uint32_t RefusedAnswerCount();

// The reason of the last of them (a kContainerBreak* code), 0 before any (the drills read it).
uint8_t LastRefusalReason();

// The client's queue, and the host's served requests. Game thread.
void Tick();

// A ContainerBreakRequest arrived (game thread, in the drain). HOST: a client's op 1, queued and served in Tick. CLIENT:
// the host's op 2 (a refusal) or op 3 (a cut made), handed on to the saw. The size is exactly a payload's and every field
// is checked here; a message that does not add up is dropped and counted.
void OnMessage(coop::net::Session& session, int senderSlot, const void* payload, size_t payloadLen);

// The session ended: everything is forgotten.
void OnDisconnect();

}  // namespace coop::props::container_break
