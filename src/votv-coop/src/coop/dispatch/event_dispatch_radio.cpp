// coop/dispatch/event_dispatch_radio.cpp -- the walkie-talkies: RadioState (any peer, relayed: whose is on) to coop::voice::radio_peers
// and RadioHaunt (host to one client) to coop::voice::radio_haunt. Each case validates at the trust boundary. The switch below is
// the family's membership declaration; nothing re-lists it. Family contract per coop/dispatch/event_dispatch.h: returns true iff
// msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/voice/radio_haunt.h"
#include "coop/voice/radio_peers.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleRadioEvent(net::Session& session, const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::RadioState: {
        net::RadioStatePayload p{};
        if (msg.payloadLen != sizeof(p) || msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: RadioState dropped (size %zu, slot %d)", static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::voice::radio_peers::OnState(p, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::RadioHaunt: {
        net::RadioHauntPayload p{};
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: RadioHaunt dropped (role, sender slot %d or size %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.kind >= net::kRadioHauntKinds) {
            UE_LOGW("event_feed: RadioHaunt kind %u is none -- dropping", static_cast<unsigned>(p.kind));
            break;
        }
        coop::voice::radio_haunt::OnHaunt(p);
        break;
    }
    default:
        return false;
    }
    return true;
}

}  // namespace coop::event_feed
