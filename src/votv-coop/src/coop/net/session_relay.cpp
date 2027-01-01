// coop/net/session_relay.cpp -- host-relay topology fan-out.

// The "host as relay hub" subsystem. In the star topology a packet from client A reaches only the
// host, so these two methods forward A's packets to the OTHER clients and peers can see each other.
// MTA has the same shape: its server relays puresync and RPC as they arrive.
//
// Session members, host role only. Session::HandleMessage calls the two relays on the net thread;
// SendReliableWhereRelayed is the host's own send to a reliable relay's receivers, on the game thread.
//
// The header rewrite is common to both relays. The forwarded datagram's senderEpoch is replaced with the
// HOST's own epoch, because from the receiving client's point of view the packet rides ITS host
// connection, whose epoch it latched, so the relayed copy must carry the host epoch to pass that
// connection-keyed latch. senderSlot is set to the true ORIGIN connection slot, so the receiver
// routes the payload to the right peer's puppet, and originContext to the host's number for that
// slot's current occupancy, so a receiver can tell a rejoined occupant's packets, numbered from zero
// again, from the last occupant's late ones (coop/net/origin_context). seq and body are preserved.

#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "session_lanes.h"  // Lane, LaneForKind (co-located private header)

#pragma warning(push)
#pragma warning(disable: 4100 4127 4191 4244 4245 4267 4310 4324 4458)
#include <steam/steamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#pragma warning(pop)

#include <cstdint>
#include <cstring>

namespace coop::net {

void Session::RelayUnreliableToOtherClients(int originSlot, const void* data, int len) {
    // Forward an unreliable datagram -- a pose, a prop pose, a voice frame -- that the host just
    // received from `originSlot` to every OTHER connected client, with the origin's seq, so a receiver
    // judges order per origin (coop/net/stream_slot.h). MTA's server re-sends a relayed puresync as a
    // packet of its own, so a client judges the server's order
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/net/CSimPlayerManager.cpp:229-249).
    if (cfg_.role != Role::Host) return;
    if (len < static_cast<int>(sizeof(PacketHeader)) || len > kMaxPacketBytes) return;
    auto* sockets = SteamNetworkingSockets();
    if (!sockets) return;
    uint8_t buf[kMaxPacketBytes];
    std::memcpy(buf, data, static_cast<size_t>(len));
    auto* h = reinterpret_cast<PacketHeader*>(buf);
    h->senderEpoch = ownEpoch_;
    h->senderSlot = static_cast<uint8_t>(originSlot);
    h->originContext = originContext_.Stamp(originSlot);
    coop::net::WriteStateTimeMs24(*h, 0);  // the origin's state time is not the relayer's -- scrub (no client-side reader)
    for (int i = 1; i < kMaxPeers; ++i) {
        if (i == originSlot) continue;
        const uint32_t hConn = peerConns_[i].load();
        if (hConn == 0) continue;
        // Pre-world gate: no pose relays to a joiner still at the menu.
        if (!IsSlotWorldReady(i)) continue;
        const EResult rc = sockets->SendMessageToConnection(
            hConn, buf, len, k_nSteamNetworkingSend_UnreliableNoDelay, nullptr);
        if (rc == k_EResultOK) {
            net_stats::AddSent(static_cast<uint32_t>(len));
            // The relay fills OTHER peers' send buffers, so it is a producer the headroom
            // estimate has to see, exactly like the direct fan-out beside it -- and for the same
            // reason it is unreliable load the send-rate law must count against the rate it bounds.
            admission_.NoteHanded(i, len);
            rateControl_.NoteUnreliableQueued(i, len);
        }
    }
}

void Session::RelayReliableToOtherClients(int originSlot, ReliableKind kind,
                                          const void* data, int len) {
    // The reliable sibling of the unreliable relay: forward a peer-originated gameplay reliable to
    // every OTHER client, on the reliable channel and the kind's priority lane. HandleMessage has
    // already filtered to relayable kinds through IsClientRelayableReliableKind.
    //
    // DoS note: a flooding client makes the host fan out one message to every other peer. Per-peer
    // relay rate limiting is not built. What does bound it is downstream and indirect: a receiver
    // stops draining at kReliableInboxSoftPause (session.cpp) while GNS buffers losslessly
    // beneath, so a flood turns into back-pressure on the sender rather than unbounded memory.
    if (cfg_.role != Role::Host) return;
    if (len < static_cast<int>(sizeof(PacketHeader)) || len > kMaxPacketBytes) return;
    // GNS availability guard (the backlog's send helper re-checks per attempt).
    if (!SteamNetworkingSockets() || !SteamNetworkingUtils()) return;
    const int laneIdx = static_cast<int>(LaneForKind(kind));
    for (int i = 1; i < kMaxPeers; ++i) {
        if (i == originSlot) continue;
        const uint32_t hConn = peerConns_[i].load();
        if (hConn == 0) continue;
        // Pre-world gate: relayed gameplay reliables (all world-mutating
        // by the relay whitelist's nature) skip a joiner still at the menu -- its
        // world-ready replay re-derives the state. Seeds arc: IsRelayEligible is
        // the NET-THREAD view of the same world-ready event (stamped at the
        // ClientWorldReady receipt) -- without it, a peer reliable received in the
        // receipt->GT-flip gap was skipped here AND missed by the ready-edge seed.
        if (!IsSlotWorldReady(i) && !IsRelayEligible(i, hConn) &&
            !IsPreWorldSendableKind(kind)) continue;
        // The relay rides the same delivery guarantee as every other reliable send. Before the
        // backlog existed, a refusal here was the worst silent-loss surface in the mod -- the
        // message was dropped without even a warning, so the field's refusal count under-reported
        // for any session past two peers. Rewrite the header on a stack copy and hand the final
        // wire bytes to the backlog.
        uint8_t wire[kMaxPacketBytes];
        std::memcpy(wire, data, static_cast<size_t>(len));
        auto* h = reinterpret_cast<PacketHeader*>(wire);
        h->senderEpoch = ownEpoch_;
        h->senderSlot = static_cast<uint8_t>(originSlot);
        h->originContext = originContext_.Stamp(originSlot);
        coop::net::WriteStateTimeMs24(*h, 0);  // the origin's state time is not the relayer's -- scrub (no client-side reader)
        if (backlog_.SendOrQueue(i, laneIdx, hConn, wire, len, admission_) == SendOutcome::Streamed)
            rateControl_.NoteReliableQueued(i, len);
    }
}

void Session::SendReliableWhereRelayed(ReliableKind kind, const void* payload, int len) {
    if (cfg_.role != Role::Host) return;
    if (len < 0 || len > kMaxReliablePayload) {
        UE_LOGW("net: SendReliableWhereRelayed rejected (len=%d > %d)", len, kMaxReliablePayload);
        return;
    }
    for (int i = 1; i < kMaxPeers; ++i) {
        const uint32_t hConn = peerConns_[i].load();
        if (hConn == 0) continue;
        // The relay's own test of who receives, above.
        if (!IsSlotWorldReady(i) && !IsRelayEligible(i, hConn) &&
            !IsPreWorldSendableKind(kind)) continue;
        SendReliableOnConn_(i, hConn, kind, payload, len, /*senderSlot*/0);
    }
}

}  // namespace coop::net
