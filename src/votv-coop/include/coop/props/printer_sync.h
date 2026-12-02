// coop/props/printer_sync.h -- a 3D print and its printed object, the host's (docs/props.md).
//
// VOTV-MP/Multivoid#49. A printedObject_C is no prop_C; it builds its mesh from the player's own model file
// (coop/props/printer_models). Files: printer_sync (install, tick, the watches), printed_object_host and
// printed_object_client (the object), printer_job_host and printer_job_client (the print).
//   PRINT. The host prints what it wants. A client's `print` is cancelled on its copy and asked of the host (PrintAsk,
//   answered by PrintReply). The host's printer runs the job; each peer's copy of the printer is parked and draws the
//   job from the host's PrinterJob, its PrinterProgress samples and its PrinterJobEnd.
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
struct PrinterJobPayload;
struct PrinterJobEndPayload;
struct PrintedStatePayload;
struct PrintedIntentPayload;
}  // namespace coop::net

namespace coop::printer_sync {

// The session and the gate's rows, from the load window's install (a joiner's world load is watched from its start).
void Install(coop::net::Session* session);

// The watches' settle, the host's enrolment and rest reads, a client's mirrors. Once per pump tick.
void Tick();

void OnAsk(int senderSlot, const coop::net::PrintAskPayload& p);                 // host
void OnReply(const coop::net::PrintReplyPayload& p);                            // client
void OnJob(const coop::net::PrinterJobPayload& p);                              // client
void OnJobEnd(const coop::net::PrinterJobEndPayload& p);                        // client
void OnState(const coop::net::PrintedStatePayload& p);                           // client
void OnIntent(int senderSlot, const coop::net::PrintedIntentPayload& p);         // host

// HOST: every printed object and every running job, to a joiner at its world-ready.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::printer_sync
