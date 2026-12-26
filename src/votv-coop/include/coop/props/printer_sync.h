// coop/props/printer_sync.h -- a 3D print and its printed object, the host's (docs/props.md).
//
// VOTV-MP/Multivoid#49. A printedObject_C is no prop_C; it builds its mesh from the player's own model file
// (coop/props/printer_models). Files: printer_sync (install, tick, the watches), printed_object_host,
// printed_object_client, printed_object_build and printed_object_swap (the object), printer_job_host and
// printer_job_client (the print), printer_internal (what they share).
//   PRINT. The host prints what it wants. A client's `print` is cancelled on its copy and asked of the host (PrintAsk,
//   answered by PrintReply). The host's printer runs the job; each peer's copy of the printer is parked and draws the
//   job from the host's PrinterJob (its mesh the model as it stands here, else a box), its PrinterProgress samples and
//   its PrinterJobEnd.
//   OBJECT. The host gives it a keyless prop element, which names it in the held-prop stream, and sends its model, hash,
//   light, bites and rest pose (PrintedState). A client spawns it, or adopts its save-loaded copy by key, and shows its
//   own model when its folder's hash matches, else the host's file (coop/printer_model) once written, else a box. A
//   client's light toggle is asked of the host; its bite is told to the host.
// Game thread.
#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>
#include <string>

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

// A printed object. It is no prop_C and its key is no name for it across peers: the element names it.
bool IsPrintedObject(void* actor);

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

// At a session's end everything goes. When the last guest leaves, the host keeps its printed objects and its jobs: the next
// guest is handed them as they stand.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// The 3D printer drill's reads of the lane (coop/dev/printer_drill). Game thread.
namespace dev {

// HOST: the first running job's latest sampled row, and the slot whose ask started it (-1 for the host's own press). False
// when no job runs.
struct HostJobView {
    uint32_t printerEid = 0;
    uint16_t job = 0;
    uint16_t seq = 0;
    float s = 0.f;
    int asker = -1;
};
bool HostJob(HostJobView& out);

// HOST: the last job that ended since the session began, with the last row it sampled. False when none has.
struct HostEndView {
    uint16_t job = 0;
    uint8_t reason = 0;
    uint32_t productEid = 0;
    uint16_t lastSeq = 0;
    float lastS = 0.f;
};
bool HostLastEnd(HostEndView& out);

// HOST: whether the puppet of `slot` stands within the printer's reach of the printer with element id `printerEid`.
bool SlotInReach(int slot, uint32_t printerEid);

// HOST: prints `name` on that printer by the road of a guest's ask, past the checks of the asker. Whether the print ran.
bool PrintAsAsked(uint32_t printerEid, const std::wstring& name);

// CLIENT: the mirror of the host's job, when one stands. `real` is built from a folder that holds the model, else a
// box. `drawn` is the reveal the first section material holds now (`drawnRead` false when there is none or it is
// unreadable); `s` is the last sample's.
struct MirrorView {
    uint32_t printerEid = 0;
    uint16_t job = 0;
    bool real = false;
    bool ending = false;
    bool sampled = false;
    uint16_t seq = 0;
    float s = 0.f;
    bool drawnRead = false;
    float drawn = 0.f;
};
bool Mirror(MirrorView& out);

// CLIENT: the sample of job `job` taken at `seq`, or the nearest within `tol` numbers of it. False when none is held.
bool SampleNear(uint16_t job, uint16_t seq, int tol, uint16_t& gotSeq, float& s);

// CLIENT: the newest sample taken. False when none has been.
bool NewestSample(uint16_t& job, uint16_t& seq);

// CLIENT: the asks sent and the replies heard since the session began, and the last reply's reason and whether its hint was
// told to the hint feed (not that its row is up).
struct ReplyView {
    uint64_t asks = 0;
    uint64_t replies = 0;
    uint8_t reason = 0;
    bool hintTold = false;
};
ReplyView Replies();

}  // namespace dev

}  // namespace coop::printer_sync
