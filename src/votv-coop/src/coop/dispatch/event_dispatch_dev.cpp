// coop/dispatch/event_dispatch_dev.cpp -- the developer-only reliable kinds: the syncer drill's load filler
// (DevLoadFiller, host to client), the pile deferral drill's report (DevParityReport) and the container join drill's
// report (DevContainerParity), both client to host. These cases moved here from event_dispatch_prop_drive.cpp. Each case
// validates at the trust boundary and hands off to its drill module. The switch below is the family's membership
// declaration; nothing re-lists it. Family contract per coop/dispatch/event_dispatch.h: true iff msg.kind is in it.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/dev/container_parity.h"     // the container join drill's report receiver
#include "coop/dev/drill_marker.h"         // a drill's ordered marker
#include "coop/dev/prop_syncer_drill.h"    // the drill's filler receiver
#include "coop/dev/pile_defer_report.h"    // the pile deferral drill's report receiver

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleDevEvent(net::Session& session,
                    const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::DevLoadFiller: {
        // HOST->CLIENT, developer only: one message of the prop syncer drill's load arm. A client never sends it;
        // the drill drops it at once when its row is off.
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: DevLoadFiller received on the host -- dropping");
            break;
        }
        if (msg.payloadLen < sizeof(net::DevLoadFillerPayload)) {
            UE_LOGW("event_feed: DevLoadFiller payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::DevLoadFillerPayload));
            break;
        }
        net::DevLoadFillerPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::dev::prop_syncer_drill::OnFiller(p.seq, p.total);
        break;
    }
    case net::ReliableKind::DevParityReport: {
        // CLIENT->HOST, developer only: one chunk of a joiner's pose report for the pile deferral drill. Refused on a
        // client; the report module drops it at once when the drill row is off.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: DevParityReport received on a client -- dropping");
            break;
        }
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) {
            UE_LOGW("event_feed: DevParityReport payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::BlobChunkPayload));
            break;
        }
        net::BlobChunkPayload chunk{};
        std::memcpy(&chunk, msg.payload, sizeof(chunk));
        const uint8_t slot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        ::coop::dev::pile_defer_report::OnChunk(chunk, slot);
        break;
    }
    case net::ReliableKind::DevContainerParity: {
        // CLIENT->HOST, developer only: one chunk of a joiner's container content report for the container join
        // drill. Refused on a client; the report module drops it at once until the drill enables it.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: DevContainerParity received on a client -- dropping");
            break;
        }
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) {
            UE_LOGW("event_feed: DevContainerParity payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::BlobChunkPayload));
            break;
        }
        net::BlobChunkPayload chunk{};
        std::memcpy(&chunk, msg.payload, sizeof(chunk));
        const uint8_t slot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        ::coop::dev::container_parity::OnChunk(chunk, slot);
        break;
    }
    case net::ReliableKind::DevDrillMarker: {
        // BOTH WAYS, developer only: a drill's ordered marker. Exact length, a pad of zero; the module drops it, and
        // says so once, until a drill enables it.
        net::DevDrillMarkerPayload p{};
        if (msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: DevDrillMarker of %zu bytes from slot %d -- dropping", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.pad != 0) {
            UE_LOGW("event_feed: DevDrillMarker with a pad that is not zero -- dropping");
            break;
        }
        ::coop::dev::drill_marker::OnMarker(msg.senderPeerSlot, p);
        break;
    }
    default:
        return false;  // not a developer kind -> event_feed tries the next family
    }
    return true;  // a developer kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
