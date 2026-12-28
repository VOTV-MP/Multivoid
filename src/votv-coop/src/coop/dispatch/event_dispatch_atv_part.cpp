// coop/dispatch/event_dispatch_atv_part.cpp -- a client's work on an ATV's wheels or spare: AtvPartIntent
// (client to host, handed to the host's judge in coop::atv_part_intent), and a client's spawn-menu ATV: AtvSpawnAsk
// (coop::atv_spawn_ask), and a wash of an ATV: AtvWash (coop::atv_wash). A wash or a use of a sink, a toilet or a
// shower rides here too: SurfaceWash (coop::surface_wash). The case validates at the trust boundary.
// The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/atv_part_intent.h"
#include "coop/interactables/atv_spawn_ask.h"
#include "coop/interactables/atv_wash.h"
#include "coop/interactables/surface_wash.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleAtvPartEvent(net::Session& session, const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::AtvPartIntent: {
        // CLIENT->HOST: a client unbolted, fitted, stowed or took a part of an ATV; the host runs the change on its
        // copy. Never relayed. coop::atv_part_intent::OnIntent judges the sender and the ATV.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: AtvPartIntent dropped (role or sender slot %d)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen != sizeof(net::AtvPartIntentPayload)) {
            UE_LOGW("event_feed: AtvPartIntent from slot %d dropped (length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::AtvPartIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::atv_part_intent::OnIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::AtvSpawnAsk: {
        // CLIENT->HOST: a client's spawn-menu ATV, asked of the host (coop::atv_spawn_ask judges it). Never relayed.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(net::AtvSpawnAskPayload)) {
            UE_LOGW("event_feed: AtvSpawnAsk dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::AtvSpawnAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::atv_spawn_ask::OnAsk(session, p, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::AtvWash: {
        // CLIENT->HOST: a client washed an ATV it does not sync. HOST->CLIENT: a wash for the ATV this client syncs. Never
        // relayed as sent: coop::atv_wash judges a client's and hands it on itself.
        const bool fromClient = msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers;
        if ((session.role() == net::Role::Host ? !fromClient : msg.senderPeerSlot != 0) ||
            msg.payloadLen != sizeof(net::AtvWashPayload)) {
            UE_LOGW("event_feed: AtvWash dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::AtvWashPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::atv_wash::OnWash(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::SurfaceWash: {
        // CLIENT->HOST: a client changed how clean a sink, a toilet or a shower is. HOST->CLIENT: the host's value. Never relayed:
        // coop::surface_wash judges a client's and tells every client itself.
        const bool fromClient = msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers;
        if ((session.role() == net::Role::Host ? !fromClient : msg.senderPeerSlot != 0) ||
            msg.payloadLen != sizeof(net::SurfaceWashPayload)) {
            UE_LOGW("event_feed: SurfaceWash dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::SurfaceWashPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::surface_wash::OnMessage(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    default:
        return false;  // not an ATV part kind -> event_feed tries the next family
    }
    return true;  // an ATV part kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
