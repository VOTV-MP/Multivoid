// coop/props/printer_sync.h -- a 3D print and its printed object, the host's (docs/props.md).
//
// VOTV-MP/Multivoid#49. A printedObject_C is no prop_C; it builds its mesh from the player's own model file
// (coop/props/printer_models).
//   PRINT. The host prints what it wants. A client's `print` is cancelled on its copy and asked of the host (PrintAsk).
//   OBJECT. The host gives it a keyless prop element, so the held-prop stream carries it, and sends its model, hash,
//   light, bites and rest pose (PrintedState). A client spawns it, or adopts its save-loaded copy by key, and builds it
//   from its own file when the hash matches. A client's light toggle is asked of the host; its bite is told to the host.
// Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PrintAskPayload;
struct PrintReplyPayload;
struct PrintedStatePayload;
struct PrintedIntentPayload;
}  // namespace coop::net

namespace coop::printer_sync {

void Install(coop::net::Session* session);

// The watches, the host's enrolment and rest reads. Once per pump tick.
void Tick();

void OnAsk(int senderSlot, const coop::net::PrintAskPayload& p);                 // host
void OnReply(const coop::net::PrintReplyPayload& p);                            // client
void OnState(const coop::net::PrintedStatePayload& p);                           // client
void OnIntent(int senderSlot, const coop::net::PrintedIntentPayload& p);         // host

// HOST: every printed object, to a joiner at its world-ready.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::printer_sync
