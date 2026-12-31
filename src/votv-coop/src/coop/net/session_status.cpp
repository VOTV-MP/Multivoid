// coop/net/session_status.cpp -- the connection state machine: the GNS status callback
// (Connecting, Connected, closed), the pending band an unproved socket waits in, admission into a
// seat, the close path's per-slot teardown, and the kick and leave entry points (their shared
// teardown, and the session's all-peers-gone edge, are session_teardown.cpp).

#include "coop/net/session.h"

#include <cstdio>

#include "coop/config/config.h"           // ResolveInt, the wire knobs
#include "coop/config/config_registry.h"  // rows::net_sendbuf_kb, read for the admission size
#include "coop/net/connect_history.h"     // the per-address connection cap at the accept edge
#include "connection_tuning.h"            // co-located: TuneConnection, kDefaultSendBufBytes
#include "coop/net/net_clock.h"           // NowMs, the net layer's one steady clock
#include "coop/net/peer_admission.h"      // the exchange state a pending entry owns
#include "coop/net/player_limit.h"        // Max: the seats the host's row offers
#include "session_bulk.h"                 // co-located: the bulk hub told of a closed connection
#include "signaling_client.h"             // co-located: DialReport, the rendezvous half of a dial
#include "ue_wrap/core/log.h"

#pragma warning(push)
#pragma warning(disable: 4100 4127 4191 4244 4245 4267 4310 4324 4458)
#include <steam/steamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>  // SteamNetworkingUtils(), the per-connection wire knobs
#pragma warning(pop)

namespace coop::net {

namespace {

// Which half of a rendezvous went quiet, or None when the joiner honestly cannot tell and the
// transport's own verdict must stand. The transport calls every dial that found nobody a timeout,
// and a player reading "no answer from the host" cannot act on it: a relay this machine never
// reached, a host whose registration died of idleness (the F-45 field defect) and a host that is
// switched off are one sentence. These are the only two separations a joiner can make WITHOUT
// asking the relay -- and asking it is refused, because an `unroutable` answer would hand every
// token holder a presence oracle for any identity it knows.
//
EndReason JudgeDial(const DialReport& d) {
    // No need to ask "did this dial ever connect", and the reason is the LINE, not ICE: a host
    // refusing at its own accept edge (the connection cap) never reaches ICE either, but its
    // close still travels the rendezvous channel as a line from its identity, which the dispatch
    // pass counts BEFORE handing it to the transport. (A ban is not among them: it is refused at
    // the identity proof, over a link already up.) So every host-decided reason arrives with
    // peerAnswered true and survives, and so does a link lost after a session ran. The one hole,
    // stated rather than waved away: a GNS-level rejection answers with SendRejectionSignal, which
    // this client keeps mute so nobody can scrape who is online, so a host that is registered but
    // has no listen socket sends nothing and reads as NoRendezvousAnswer -- whose own sentence
    // ("may be offline") covers it, which is why the mute stays.
    if (d.peerAnswered) return EndReason::None;
    switch (d.registration) {
    case DialReport::Registration::Down:
        // Never registered with the relay at any point of this dial -- no socket, or one that
        // never finished registering. The claim is about US and names no fault of the host's.
        return EndReason::RendezvousUnreachable;
    case DialReport::Registration::Live:
        // The relay answered our own name within one probe interval, so the routing works right
        // now and the destination is the part that is missing. Deliberately does NOT claim the
        // host is unregistered: a wedged host process, and a relay queue that dropped our line,
        // look the same from here, and the sentence states the observation rather than a cause.
        return EndReason::NoRendezvousAnswer;
    case DialReport::Registration::Unknown:
        // Our own half is not settled -- the first echo still in flight, a stale one, or a
        // registration that went away after this dial began on a live one. Saying either code here
        // would be a guess, so the transport's verdict stands.
        break;
    }
    return EndReason::None;
}

// The host's accept policy, shared by both accept sites (the Connecting edge, and the Connected
// branch when GNS skips Connecting): the flood history, then the per-address connection cap. None
// accepts; otherwise the code the refused peer is told, with whyOut as the close text. It runs before AcceptConnection,
// so a refusal costs no handshake and no band entry. The ban list is not asked here: no id is
// proved yet, and on the internet lane no address either; it is asked at the identity proof
// (HandlePendingMessage). MTA checks its join flood at the join packet, inside the
// password check (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1916-1919),
// so a wrong-password join is not counted there; ours counts every accepted connection,
// because what the cap protects is the accept and the save capture behind the seat, not the
// join alone. The cap counts here only where the transport already knows an address; on the
// internet lane no route exists yet at this edge, so `countedOut` stays false and the proof
// counts the arrival (peer_admission), by the address its route reports by then or by the
// identity it proves over a relay, never by one merely claimed.
EndReason AcceptPolicy(ISteamNetworkingSockets* sockets, HSteamNetConnection hConn,
                       char* whyOut, int whyLen, bool* countedOut) {
    if (whyOut && whyLen > 0) whyOut[0] = '\0';
    *countedOut = false;
    char ip[SteamNetworkingIPAddr::k_cchMaxString] = {};
    SteamNetConnectionInfo_t cinfo{};
    if (sockets->GetConnectionInfo(hConn, &cinfo)) {
        cinfo.m_addrRemote.ToString(ip, sizeof(ip), /*bWithPort*/false);
    }
    connect_history::Key key;
    if (connect_history::KeyFromAddressBytes(cinfo.m_addrRemote.m_ipv6, key)) {
        // A source the host ended for flooding stays refused for the flood history's window, before it counts here.
        const connect_history::Verdict f = connect_history::Floods().Blocked(key, NowMs());
        if (f.refused) {
            if (whyOut && whyLen > 0)
                std::snprintf(whyOut, static_cast<size_t>(whyLen),
                              "this machine sent the host more than a player can; try again in %llu s",
                              static_cast<unsigned long long>((f.retryMs + 999) / 1000));
            UE_LOGW("net: flood history -- %s was ended for flooding; refusing for %llu s [%s]",
                    ue_wrap::log::Addr(ip).c_str(), static_cast<unsigned long long>((f.retryMs + 999) / 1000),
                    Describe(EndReason::ReliableFlood).id);
            return EndReason::ReliableFlood;
        }
        *countedOut = true;
        const connect_history::Verdict v = connect_history::Connects().Note(key, NowMs());
        if (v.refused) {
            const auto& policy = connect_history::Connects().GetPolicy();
            if (whyOut && whyLen > 0)
                std::snprintf(whyOut, static_cast<size_t>(whyLen),
                              "%d connections from your address in the last %llu s; try "
                              "again in %llu s", v.count,
                              static_cast<unsigned long long>(policy.windowMs / 1000),
                              static_cast<unsigned long long>((v.retryMs + 999) / 1000));
            UE_LOGW("net: connect cap -- %s made %d connections in the last %llu s; refusing "
                    "for %llu s [%s]", ue_wrap::log::Addr(ip).c_str(), v.count,
                    static_cast<unsigned long long>(policy.windowMs / 1000),
                    static_cast<unsigned long long>((v.retryMs + 999) / 1000),
                    Describe(EndReason::ConnectFlood).id);
            return EndReason::ConnectFlood;
        }
    }
    return EndReason::None;
}

}  // namespace

// --- the pending (unadmitted) band ---
// session.h says why it is a band and not a per-slot flag: the seats are few, and an unadmitted socket
// holding one would let as many silent sockets lock the lobby.

int Session::ParkPending(uint32_t hConn) {
    for (int i = 0; i < kMaxPending; ++i) {
        uint32_t expected = 0;
        if (pendingConns_[i].compare_exchange_strong(expected, hConn)) {
            pendingSinceMs_[i].store(NowMs(), std::memory_order_release);
            return i;
        }
    }
    // Band full: evict rather than refuse the arrival. An unproved socket has no standing over an
    // arriving one, and the band's occupancy is attacker-timed (open eight sockets, say nothing),
    // so a refusal turns every real friend away until the sweep. Progress first, age second: an
    // entry with an open exchange is never evicted for one that has said nothing, so a flood must
    // complete a real exchange per socket. The band itself does not count by address: the P2P
    // edge has no remote address, and one household NAT would share a row. The per-address
    // connection cap lives one step earlier, in AcceptPolicy, where an address exists.
    int oldest = -1;
    uint64_t oldestMs = 0;
    for (int pass = 0; pass < 2 && oldest < 0; ++pass) {
        const bool wantSilent = (pass == 0);
        for (int i = 0; i < kMaxPending; ++i) {
            if (wantSilent && coop::net::peer_admission::HostHasOpenExchange(i)) continue;
            const uint64_t t = pendingSinceMs_[i].load(std::memory_order_acquire);
            if (oldest < 0 || t < oldestMs) { oldestMs = t; oldest = i; }
        }
    }
    if (oldest < 0) oldest = 0;  // unreachable: pass 2 considers every entry
    const uint32_t victim = pendingConns_[oldest].exchange(hConn);
    pendingSinceMs_[oldest].store(NowMs(), std::memory_order_release);
    coop::net::peer_admission::HostForgetPending(oldest);
    if (victim != 0) {
        UE_LOGW("net: pending band full -- evicting the OLDEST un-proved socket "
                "0x%08x (idx %d, %llu ms) to make room for the arrival [%s]",
                static_cast<unsigned>(victim), oldest,
                static_cast<unsigned long long>(NowMs() - oldestMs),
                Describe(EndReason::TooSlowToProve).id);
        EndPendingSocket(victim, EndReason::TooSlowToProve, "too slow to prove your identity");
    }
    return oldest;
}

void Session::SweepPending() {
    // The band's deadline: an entry older than kPendingDeadlineMs is closed.
    const uint64_t now = NowMs();
    for (int i = 0; i < kMaxPending; ++i) {
        const uint32_t hConn = pendingConns_[i].load(std::memory_order_acquire);
        if (hConn == 0) continue;
        const uint64_t since = pendingSinceMs_[i].load(std::memory_order_acquire);
        if (since == 0 || now - since < kPendingDeadlineMs) continue;
        UE_LOGW("net: PENDING %d (h=0x%08x) never proved its identity in %llu ms "
                "-- closing [%s]", i, static_cast<unsigned>(hConn),
                static_cast<unsigned long long>(now - since),
                Describe(EndReason::IdentityProofTimedOut).id);
        pendingConns_[i].store(0, std::memory_order_release);
        pendingSinceMs_[i].store(0, std::memory_order_release);
        coop::net::peer_admission::HostForgetPending(i);
        EndPendingSocket(hConn, EndReason::IdentityProofTimedOut, "identity proof timed out");
    }
}

void Session::RetirePending(int pendIdx, uint32_t hConn, EndReason code, const char* reason) {
    if (pendIdx >= 0 && pendIdx < kMaxPending) {
        // Clear by handle, not blindly: a failed CAS means the entry is already someone else's.
        uint32_t expected = hConn;
        if (pendingConns_[pendIdx].compare_exchange_strong(expected, 0)) {
            pendingSinceMs_[pendIdx].store(0, std::memory_order_release);
            coop::net::peer_admission::HostForgetPending(pendIdx);
        }
    }
    EndPendingSocket(hConn, code, reason);
}

void Session::EndPendingSocket(uint32_t hConn, EndReason code, const char* reason) {
    UE_LOGI("net: socket 0x%08x ended without a seat [%s]", static_cast<unsigned>(hConn),
            Describe(code).id);
    if (auto* sockets = SteamNetworkingSockets())
        sockets->CloseConnection(static_cast<HSteamNetConnection>(hConn),
                                 ToTransportEnd(code),
                                 reason ? reason : Describe(code).text, /*bEnableLinger*/false);
}

void Session::ReleasePending(uint32_t hConn) {
    if (hConn == 0) return;
    for (int i = 0; i < kMaxPending; ++i) {
        uint32_t cur = hConn;
        if (pendingConns_[i].compare_exchange_strong(cur, 0)) {
            pendingSinceMs_[i].store(0, std::memory_order_release);
            // The exchange state dies with the entry: the band recycles indices, and a row left
            // open would let the next socket at this index answer the previous socket's challenge.
            coop::net::peer_admission::HostForgetPending(i);
        }
    }
}

void Session::SetProvedGuidForSlot(int slot, uint32_t generation, const std::string& guid) {
    if (slot < 0 || slot >= kMaxPeers) return;
    std::lock_guard<std::mutex> lk(provedGuidMutex_);
    provedGuidBySlot_[slot].generation = generation;
    provedGuidBySlot_[slot].guid = guid;
}

std::string Session::ProvedGuidForSlot(int slot) const {
    if (slot < 0 || slot >= kMaxPeers) return {};
    std::lock_guard<std::mutex> lk(provedGuidMutex_);
    return provedGuidBySlot_[slot].guid;
}

std::string Session::ProvedGuidForSlotWithToken(int slot, uint32_t expectedGeneration) const {
    if (slot < 0 || slot >= kMaxPeers || expectedGeneration == 0) return {};
    std::lock_guard<std::mutex> lk(provedGuidMutex_);
    const ProvedId& p = provedGuidBySlot_[slot];
    return p.generation == expectedGeneration ? p.guid : std::string();
}

int Session::AdmitPending(int pendingIdx, uint32_t hConn, bool rejoin) {
    // The band index must still belong to this connection; not reachable today (ParkPending runs
    // only under RunCallbacks, never between two messages of a batch), but a reassigned index would
    // lose the new occupant's entry and the sweep that closes it.
    if (pendingIdx >= 0 && pendingIdx < kMaxPending &&
        pendingConns_[pendingIdx].load(std::memory_order_acquire) != hConn) {
        return -1;
    }
    // The seat is spent here and nowhere else, in the accept edge's old order: the generation is
    // minted before the peerConns_ store, so any observer that can see the connection can see who
    // owns it.
    const int slot = FindFreePeerSlotForClient(rejoin);
    if (slot < 0) return -1;  // the host's limit of ADMITTED players is reached, or no slot is free
    auto* sockets = SteamNetworkingSockets();
    if (!sockets) return -1;
    sockets->SetConnectionUserData(static_cast<HSteamNetConnection>(hConn), slot);
    peerGenBySlot_[slot].store(MintPeerGeneration(), std::memory_order_release);
    originContext_.Admit(slot);  // the occupancy's number, stamped into what the host relays of it
    // GEN: mint -- the admitted peer takes the slot (the generation store is the line above).
    peerConns_[slot].store(hConn);
    // The peer is now entitled to everything a connected peer gets.
    FinishPeerConnected(slot, hConn);
    if (pendingIdx >= 0 && pendingIdx < kMaxPending) {
        pendingConns_[pendingIdx].store(0, std::memory_order_release);
        pendingSinceMs_[pendingIdx].store(0, std::memory_order_release);
    }
    UE_LOGI("net: ADMITTED pending conn 0x%08x -> slot %d (%d/%d seated)",
            static_cast<unsigned>(hConn), slot, connectedPeerCount(), player_limit::Max() - 1);
    return slot;
}

int Session::SeatedPlayers() const {
    int seated = 1;  // the host
    for (int i = 1; i < kMaxPeers; ++i) {
        if (peerConns_[i].load() != 0) ++seated;
    }
    return seated;
}

int Session::FindFreePeerSlotForClient(bool rejoin) {
    // Host: the lowest unoccupied client slot; slot 0 is the host itself. A slot is free when its
    // teardown has finished: the generation clear is that teardown's last per-slot write, so no
    // successor can be seated while a predecessor's state is still being cleared.
    //
    // The host's limit (net.max_players) counts SEATED players, the host among them: two is the host
    // and one friend. It is judged here, at admission, so a join that waited while the limit moved is
    // judged against the limit of its own admission, and a lower limit never removes a seated player:
    // it only refuses the next join. A rejoin is that same player taking back the seat its own older
    // connection just lost, so it is never held to the limit (a limit lowered under a seated player
    // would otherwise turn their reconnect into a removal).
    // MTA decides the same limit when a connection arrives (CConnectManager.cpp:306 shows its client
    // the queue, the soft limit under the hard one of CMainConfig.cpp:1062); ours decides after the
    // identity proof, because a rejoin and a ban are judged on the proved identity.
    if (!rejoin && SeatedPlayers() >= player_limit::Max()) return -1;
    for (int i = 1; i < kMaxPeers; ++i) {
        if (peerConns_[i].load() == 0 &&
            peerGenBySlot_[i].load(std::memory_order_acquire) == 0) return i;
    }
    return -1;
}

int Session::FindPeerSlotForConn(uint32_t hConn) {
    for (int i = 0; i < kMaxPeers; ++i) {
        if (peerConns_[i].load() == hConn) return i;
    }
    return -1;
}

void Session::ResetPeerRemoteState(int peerSlot) {
    // remoteMutex_ held by the caller.
    if (peerSlot < 0 || peerSlot >= kMaxPeers) return;
    ResetOriginStreams(peerSlot);
    // The slot's occupancy is forgotten with its connection: the next latches from its first packet.
    originContext_.Clear(peerSlot);
    // On a client slot 0 is the host, and its own streams -- the clock, the download sim, the dish and
    // reel poses, the batches -- go with the link: their sequence is the host process's counter, so a
    // client judging a restarted host's against the last host's would drop every one until the new
    // counter passed the old. A host never stores these: every store of them refuses a client's.
    if (peerSlot == 0) host_.Reset();
    // Clear the latched senderEpoch so the next connection on this slot re-latches on its first
    // packet; a reconnecting peer's fresh epoch would otherwise fail the compare.
    expectedEpoch_[peerSlot] = 0;
}

// The streams the relay carries of one origin -- pose, prop, ragdoll, hand, desk cursor, RPG pose -- and their
// refusal streak, and nothing of the connection: a new occupancy of the slot starts these over while
// the host connection it rides stays latched. remoteMutex_ held by the caller.
void Session::ResetOriginStreams(int peerSlot) {
    if (peerSlot < 0 || peerSlot >= kMaxPeers) return;
    streamRefusals_.Clear(peerSlot);
    origin_[peerSlot].Reset();
}

int Session::connectedPeerCount() const {
    // Only peers whose lanes are configured: counting a slot set at Connecting but not yet ready
    // delays the aggregate Disconnected transition and fans a snapshot out to a half-open
    // connection.
    int n = 0;
    for (int i = 0; i < kMaxPeers; ++i) {
        if (peerConns_[i].load() != 0 && peerLanesConfigured_[i].load()) ++n;
    }
    return n;
}

int Session::pendingPeerCount() const {
    // The unadmitted band: a socket sits here for the whole challenge round trip, during which
    // connectedPeerCount() reads zero, so "nobody is here" is the sum.
    int n = 0;
    for (int i = 0; i < kMaxPending; ++i) {
        if (pendingConns_[i].load(std::memory_order_acquire) != 0) ++n;
    }
    return n;
}

// Everything a peer gets the moment it is entitled to be one: the lanes, the send-buffer mirror,
// the flag IsSlotReady() reads, and the host's AssignPeerSlot. A shared function, not a copy: on
// a host the seat is spent in AdmitPending, long after the Connected callback, and a copy left in
// that callback once admitted a peer without ever sending AssignPeerSlot.
void Session::FinishPeerConnected(int slot, uint32_t hConn) {
    TuneConnection(hConn, rateControl_.Enabled(), rateControl_.PinnedRateKbs());
    // Mirror the buffer size the connection runs with (the knob or the default); the headroom
    // rule every reliable send path obeys is measured against it.
    {
        const long bufKb =
            coop::config::ResolveInt(coop::config_registry::rows::net_sendbuf_kb);
        admission_.SetSendBufBytes((bufKb > 0) ? static_cast<int>(bufKb) * 1024
                                               : kDefaultSendBufBytes);
    }
    // The ready flag flips only after ConfigureConnectionLanes returns, so a reader sees the slot
    // ready only once the per-kind lane mapping is live; the release pairs with IsSlotReady's load.
    peerLanesConfigured_[slot].store(true, std::memory_order_release);
    if (state_.load() != ConnState::Connected) {
        state_.store(ConnState::Connected);
    }
    UE_LOGI("net: peer slot %d CONNECTED (%s, h=0x%08x)",
            slot, cfg_.role == Role::Host ? "host" : "client",
            static_cast<unsigned>(hConn));
    // The host tells the client which slot it holds: the host is the only authority on slot
    // assignment, so two clients cannot collide. Net thread; SendReliableToSlot is thread-safe.
    if (cfg_.role == Role::Host) {
        AssignPeerSlotPayload p{};
        p.slot = static_cast<uint8_t>(slot);
        // The host's local Player Element id rides along so the client registers the host's mirror
        // in slot 0. Read on the net thread: net_pump allocates the host's Element every tick and
        // it lives for the session, so the read is well-defined unless the client connects in the
        // boot window before the first pump tick, when it reads kInvalidId and the client falls
        // back to non-mirror routing.
        p.hostElementId = hooks_.localPlayerElementId ? hooks_.localPlayerElementId() : kNoHostElementId;
        if (!SendReliableToSlot(slot, ReliableKind::AssignPeerSlot, &p, sizeof(p))) {
            UE_LOGW("net: SendReliableToSlot(AssignPeerSlot=%d) failed", slot);
        } else {
            UE_LOGI("net: sent AssignPeerSlot slot=%d hostElementId=0x%08x to client",
                    slot, p.hostElementId);
        }
    }
}

void Session::HandleConnStatusChanged(void* info) {
    auto* cb = static_cast<SteamNetConnectionStatusChangedCallback_t*>(info);
    const HSteamNetConnection hConn = cb->m_hConn;
    const auto oldState = cb->m_eOldState;
    const auto newState = cb->m_info.m_eState;
    auto* sockets = SteamNetworkingSockets();

    // --- host: an incoming connection ---
    if (cfg_.role == Role::Host &&
        oldState == k_ESteamNetworkingConnectionState_None &&
        newState == k_ESteamNetworkingConnectionState_Connecting) {
        // A queued state change can outlive the connection: a child the listen socket's close
        // destroyed after the last RunCallbacks leaves a Connecting that nothing may accept.
        if (!sockets->GetConnectionInfo(hConn, nullptr)) return;
        // The accept policy before the accept: the connection cap, at the edge that costs no slot
        // and no handshake. A session that is stopping refuses instead (Stop's linger loop pumps
        // callbacks with running_ already false), so nothing parks after the band is emptied.
        char why[128] = {};
        bool counted = false;
        EndReason refusal = EndReason::HostStopped;
        if (running_.load()) {
            refusal = AcceptPolicy(sockets, hConn, why, sizeof(why), &counted);
        } else {
            std::snprintf(why, sizeof(why), "session stop");
        }
        if (refusal != EndReason::None) {
            const char* text = why[0] ? why : Describe(refusal).text;
            UE_LOGW("net: rejecting incoming connection [%s] '%s'", Describe(refusal).id,
                    why[0] ? ue_wrap::log::Text(why).c_str() : text);
            EndPendingSocket(hConn, refusal, text);
            return;
        }
        const EResult rc = sockets->AcceptConnection(hConn);
        if (rc != k_EResultOK) {
            UE_LOGW("net: AcceptConnection rc=%d [%s]", static_cast<int>(rc),
                    Describe(EndReason::AcceptFailed).id);
            sockets->CloseConnection(hConn, ToTransportEnd(EndReason::AcceptFailed),
                                     "accept failed", false);
            return;
        }
        // No seat is spent here: the connection is parked, and the seat is spent in AdmitPending
        // and nowhere else (a seat spent at accept gave anyone who opened a socket a player number,
        // a puppet in every world and the whole person fan-out, since the roster births a row on
        // IsSlotReady alone). Never fails: a full band evicts its oldest unproved entry.
        const int pend = ParkPending(hConn);
        // The edge's own verdict rides the band entry: the proof counts what the edge could not.
        peer_admission::HostMarkCountedAtEdge(pend, counted);
        // Tagged with the pending id, outside [1, kMaxPeers), so the one drain site routes this
        // connection's traffic to the admission handler and nowhere else.
        sockets->SetConnectionUserData(hConn, kPendingTag | pend);
        // Add to the host's PollGroup so we drain all clients with one call.
        const uint32_t hPoll = hPollGroup_.load();
        if (hPoll != 0) {
            sockets->SetConnectionPollGroup(hConn, static_cast<HSteamNetPollGroup>(hPoll));
        }
        UE_LOGI("net: host accepted client into PENDING %d (h=0x%08x) -- no seat until admitted",
                pend, static_cast<unsigned>(hConn));
        return;
    }

    // --- both roles: transitions on an existing connection ---

    // Client: ICE is negotiating a path to the host (P2P only); the join screen names it.
    if (cfg_.role == Role::Client &&
        newState == k_ESteamNetworkingConnectionState_FindingRoute) {
        linkStage_.store(static_cast<uint8_t>(LinkStage::FindingRoute),
                         std::memory_order_release);
        return;
    }

    if (newState == k_ESteamNetworkingConnectionState_Connected) {
        int slot = FindPeerSlotForConn(hConn);
        // GNS may skip the None to Connecting transition (its header says so); on a host such a
        // connection has no band entry yet, so it is parked here.
        if (slot < 0 && cfg_.role == Role::Host) {
            // The second accept site runs the same policy as the first: park, never seat. A
            // connection reaching Connected with no slot is either already parked (the normal path)
            // or one where GNS skipped Connecting, which never met the connection cap, so the cap
            // runs here.
            if (!IsPendingConn(hConn)) {
                // A queued state change can outlive the connection: GNS delivers callbacks it
                // queued before this side closed the handle (steamnetworkingsockets_udp.cpp:1318-1334
                // queues Connected inside the accept). A handle that no longer exists was ended by
                // this side, which logged its end; nothing is parked or refused for it.
                if (!sockets->GetConnectionInfo(hConn, nullptr)) return;
                char why[128] = {};
                bool counted = false;
                EndReason refusal = EndReason::HostStopped;
                if (running_.load()) {
                    refusal = AcceptPolicy(sockets, hConn, why, sizeof(why), &counted);
                } else {
                    std::snprintf(why, sizeof(why), "session stop");
                }
                if (refusal != EndReason::None) {
                    const char* text = why[0] ? why : Describe(refusal).text;
                    UE_LOGW("net: rejecting late-register connection [%s] '%s'",
                            Describe(refusal).id, why[0] ? ue_wrap::log::Text(why).c_str() : text);
                    EndPendingSocket(hConn, refusal, text);
                    return;
                }
                const int pend = ParkPending(hConn);
                peer_admission::HostMarkCountedAtEdge(pend, counted);
                sockets->SetConnectionUserData(hConn, kPendingTag | pend);
                const uint32_t hPoll = hPollGroup_.load();
                if (hPoll != 0) {
                    sockets->SetConnectionPollGroup(hConn, static_cast<HSteamNetPollGroup>(hPoll));
                }
                UE_LOGI("net: late-parked PENDING %d (Connecting was skipped, h=0x%08x)",
                        pend, static_cast<unsigned>(hConn));
            }
            // The lanes are configured at admission, not here: an unadmitted peer has no seat, and
            // the exchange rides raw sends that need only the handle.
            return;
        }
        if (slot < 0) {
            UE_LOGW("net: Connected on unknown connection h=0x%08x (role=%s)",
                    static_cast<unsigned>(hConn),
                    cfg_.role == Role::Host ? "host" : "client");
            return;
        }
        // Here role == Client and slot == 0 (a host's inbound connections are parked above). The
        // link is not finished here: the client opens the admission exchange and finishes the link
        // in FinishClientLink when the host's AssignPeerSlot proves it was admitted, so "the socket
        // is up" triggers nothing IsSlotReady gates.
        linkStage_.store(static_cast<uint8_t>(LinkStage::SocketUp), std::memory_order_release);
        if (!peer_admission::ClientOnConnected(*this, hConn)) {
            // Say why on the flee path: a silent close reads as "the host vanished", the one thing
            // it is not.
            LeaveHost(EndReason::IdentityExchange,
                      "could not start the identity exchange with this host");
        }
        return;
    }

    if (newState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
        newState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
        const int slot = FindPeerSlotForConn(hConn);
        // A pending connection has no slot, so the slot teardown below is a no-op for it; its band
        // entry is freed here, unconditionally (releasing a handle that was never parked is a
        // no-op).
        ReleasePending(hConn);
        UE_LOGW("net: peer slot %d closed (oldState=%d end=%d [%s] reason='%s')",
                slot, static_cast<int>(oldState), cb->m_info.m_eEndReason,
                Describe(FromTransportEnd(cb->m_info.m_eEndReason)).id,
                ue_wrap::log::Text(cb->m_info.m_szEndDebug).c_str());
        // Client, slot 0: the host closed our connection (kick, ban, quit, crash); stash GNS's
        // reason so net_pump can say why before fleeing.
        if (cfg_.role == Role::Client && slot == 0) {
            // Ask the rendezvous which half went quiet, before the lock (it takes the signaling
            // client's own, and no path holds both). A LanDirect dial has no rendezvous to ask.
            EndReason rendezvous = EndReason::None;
            if (cfg_.topology == Topology::P2P && signaling_) {
                const DialReport dial = signaling_->ReportDial();
                rendezvous = JudgeDial(dial);
                if (rendezvous != EndReason::None) {
                    UE_LOGW("net: the rendezvous names this dial [%s] -- %u line(s) addressed to "
                            "'%s', %s came back, and our own registration %s",
                            Describe(rendezvous).id, dial.linesToPeer, cfg_.hostIdentity.c_str(),
                            dial.peerAnswered ? "something" : "nothing",
                            dial.registration == DialReport::Registration::Live
                                ? "was live (the relay answered our own name within one probe)"
                                : "was never established during this dial");
                }
            }
            {   std::lock_guard<std::mutex> lk(hostCloseMutex_);
                // Do not overwrite a reason we set ourselves (a refused exchange names why); GNS's
                // reason for a close we initiated is the generic one.
                if (hostClose_.code == EndReason::None) {
                    // The rendezvous wins when it has something to say, and it only ever speaks
                    // for a dial NOTHING came back from -- see JudgeDial above. Its detail is
                    // deliberately empty: the sentence is complete on its own, and the evidence
                    // (who we dialled, how many lines we sent it, what our own registration was
                    // doing) belongs in the log, where a reader can act on it.
                    hostClose_.code = rendezvous != EndReason::None
                                          ? rendezvous : FromTransportEnd(cb->m_info.m_eEndReason);
                    hostClose_.text = rendezvous != EndReason::None
                                          ? std::string() : cb->m_info.m_szEndDebug;
                }
            }
            // The exchange dies with the link: a `proved` flag surviving into the next connection
            // would seat us on an unchallenged host.
            peer_admission::ClientReset();
        }
        // The close path is one of the exclusive claimants of a slot, like Kick, KickWithToken and
        // LeaveHost: it takes the slot by CAS on the handle it found. A kick that already took it
        // runs the whole per-slot teardown, so this path then does only what concerns the handle.
        bool owned = false;
        if (slot >= 0) {
            // GEN: clear -- deferred to the END of this close path, after the inbox erase: its
            // drop to 0 is what tells the ledger the slot emptied, and clearing it here would let
            // a still-queued reliable from this peer dispatch after the teardown.
            uint32_t expect = hConn;
            owned = peerConns_[slot].compare_exchange_strong(expect, 0);
        }
        if (owned) {
            peerLanesConfigured_[slot].store(false, std::memory_order_release);
            // The departing peer's queued reliable state dies with it, and so does the link
            // measurement: the next occupant's GNS counters start at zero, so ours must too.
            backlog_.FreeSlot(slot);
            rateControl_.FreeSlot(slot);
            admission_.FreeSlot(slot);
            relayEligible_[slot].store(0, std::memory_order_release);
            bulk_->ConnClosed(hConn);  // its streams end on the next game tick
        }
        // A terminal state requires CloseConnection to release the handle (the GNS header).
        sockets->CloseConnection(hConn, 0, nullptr, false);

        // Per-slot reset, so a reconnecting peer (seq from 0) is not stale-dropped.
        { std::lock_guard<std::mutex> lk(remoteMutex_);
          if (owned) ResetPeerRemoteState(slot); }

        // Drop the reliables still queued from the departing peer: a PropSpawn from a ghost landing
        // after the slot cleared could never be destroyed.
        if (owned) {
            std::lock_guard<std::mutex> lk(reliableInboxMutex_);
            for (auto it = reliableInbox_.begin(); it != reliableInbox_.end();) {
                if (it->senderPeerSlot == slot) it = reliableInbox_.erase(it);
                else ++it;
            }
        }

        // The generation clear is the last per-slot write of the close path, after the inbox erase
        // (under a different mutex), so a reader that sees 0 sees an inbox already drained of this
        // peer, and FindFreePeerSlotForClient hands the slot out only after it. It runs only for
        // the path that claimed the slot: a racing kick's teardown owns the clear otherwise, and a
        // second one would wipe a successor seated in between.
        // A client's slots 1 to kMaxPeers-1 are the other players as the host relayed them, and they end with
        // the link: the host link's close resets every slot and empties the whole inbox.
        if (owned && cfg_.role == Role::Client && slot == 0) {
            { std::lock_guard<std::mutex> lk(remoteMutex_);
              for (int i = 0; i < kMaxPeers; ++i) ResetPeerRemoteState(i); }
            { std::lock_guard<std::mutex> lk(reliableInboxMutex_); reliableInbox_.clear(); }
        }
        if (owned) {
            SetProvedGuidForSlot(slot, 0, std::string());  // the identity dies with the seat
            peerGenBySlot_[slot].store(0, std::memory_order_release);
        }

        // The all-peers-gone edge is not written here: this close only marks it due, and
        // UpdateAggregateState writes it at the top of the net loop's next pass, the only writer
        // of that edge (a seat admitted in this pass is counted by then, never raced). state_ has
        // other writers: Start, Stop, and the admission's Connected store (FinishPeerConnected).
        aggregateDue_.store(true);
    }
}

bool Session::KickWithToken(int peerSlot, uint32_t expectedGeneration, EndReason code,
                            const char* reason) {
    if (peerSlot < 1 || peerSlot >= kMaxPeers) return false;
    if (expectedGeneration == 0) return false;  // an empty-slot token can never authorize a kick
    const uint32_t hConnAtCapture = peerConns_[peerSlot].load();
    if (hConnAtCapture == 0) return false;
    // Compare the captured token against the live authority; stale means refuse.
    const uint32_t liveGen = peerGenBySlot_[peerSlot].load(std::memory_order_acquire);
    if (liveGen != expectedGeneration) {
        UE_LOGW("net: kick/ban on slot %d REFUSED -- the captured occupant (gen %u) is gone; "
                "the slot now holds gen %u", peerSlot,
                static_cast<unsigned>(expectedGeneration), static_cast<unsigned>(liveGen));
        return false;
    }
    // GEN: clear -- the claim only; the generation itself is cleared after the inbox erase,
    // exactly like the other two close paths: by the net thread at the end of KickClaimed's
    // teardown when this runs there, from RunPendingFrees when it does not (Stop clears the
    // rest after the net thread's join). Claim by handle,
    // not by slot: the generation check can go stale between these two instructions (the net
    // thread closes and re-accepts), and a plain exchange(0) would hand us the successor's
    // connection; the CAS fails on a different handle.
    uint32_t claimed = hConnAtCapture;
    if (!peerConns_[peerSlot].compare_exchange_strong(claimed, 0)) {
        UE_LOGW("net: kick/ban on slot %d REFUSED -- the connection changed under us", peerSlot);
        return false;
    }
    return KickClaimed(peerSlot, hConnAtCapture, code, reason);
}

bool Session::GetPeerAddressWithToken(int peerSlot, uint32_t expectedGeneration,
                                      char* out, int outLen) const {
    if (out && outLen > 0) out[0] = '\0';
    if (peerSlot < 0 || peerSlot >= kMaxPeers) return false;
    if (expectedGeneration == 0) return false;
    if (peerGenBySlot_[peerSlot].load(std::memory_order_acquire) != expectedGeneration)
        return false;
    return GetPeerAddress(peerSlot, out, outLen);
}

bool Session::Kick(int peerSlot, EndReason code, const char* reason) {
    // Slot 0 is the host itself, never kickable.
    if (peerSlot < 1 || peerSlot >= kMaxPeers) return false;
    // GEN: clear -- deferred to the end of the teardown, exactly as the ClosedByPeer path does
    // (on the net thread; an off-thread caller leaves it to RunPendingFrees).
    // Claim the slot atomically so a concurrent ClosedByPeer on the net thread and this kick
    // cannot both run the teardown (0 back means someone already closed it). This site is an
    // exchange, not a store: a census of `.store(` alone MISSES it, and missing it would leave a
    // kicked slot holding a live generation, so the ledger would never see the row empty.
    const uint32_t hConn = peerConns_[peerSlot].exchange(0);
    if (hConn == 0) return false;
    return KickClaimed(peerSlot, hConn, code, reason);
}

// A slot's send backlog tripped a fatal bound (no progress with a non-empty queue, or the byte
// cap): queued until sent or connection-fatal, never warn-and-drop, so the connection is closed
// and the backlog dies with it. Host: kick the slot; client: slot 0 is the host link, the same
// teardown. A draining link never gets here (progress resets the timer).
void Session::FatalCloseSlot(int slot, const char* reason) {
    UE_LOGE("net: send backlog FATAL for slot %d -- %s; closing the connection [%s] "
            "(delivery guarantee: never silently drop)", slot, reason ? reason : "?",
            Describe(cfg_.role == Role::Host ? EndReason::HostBacklogFatal
                                             : EndReason::ClientBacklogFatal).id);
    if (cfg_.role == Role::Host) {
        Kick(slot, EndReason::HostBacklogFatal, reason);
        return;
    }
    if (slot != 0) return;  // a client only owns its host link
    LeaveHost(EndReason::ClientBacklogFatal, reason ? reason : "send backlog fatal");
}

// A client ending its own host link: every path where we decide to leave (an admission refusal, a
// host that tried to seat us unproved, an exchange that could not start, a fatal backlog) comes
// through here. GNS posts no status callback for a connection we close, so a bare CloseConnection
// left state_ at Handshaking forever and net_pump's connect-fail edge, the only consumer of the
// reason, never fired: right on the wire, mute on screen. KickClaimed's tail marks the aggregate
// state due, so a departure we author and one we suffer leave the session the same: the net
// loop's next pass downgrades it. Net thread.
void Session::LeaveHost(EndReason code, const char* why) {
    if (cfg_.role != Role::Client) return;
    {   // FIRST WRITER WINS, matching the ClosedByPeer branch: a refusal names the
        // real cause, and whatever the teardown trips afterwards is a consequence.
        // Overwriting would hand the player the symptom instead of the reason.
        std::lock_guard<std::mutex> lk(hostCloseMutex_);
        if (hostClose_.code == EndReason::None) {
            hostClose_.code = code;
            hostClose_.text = why ? why : "";
        }
    }
    // GEN: none -- CLIENT side: slot 0 is the host LINK handle, not a peer-slot occupancy. The
    // client owns no roster generations and the flee path tears down whole.
    const uint32_t hConn = peerConns_[0].exchange(0);
    if (hConn == 0) return;  // already claimed by another path; its teardown owns it
    KickClaimed(0, hConn, code, why);
}

HostClose Session::TakeHostCloseReason() {
    std::lock_guard<std::mutex> lk(hostCloseMutex_);
    HostClose r = std::move(hostClose_);
    hostClose_ = HostClose{};  // move may leave the string valid-but-unspecified; force empty
    return r;
}

bool Session::GetPeerAddress(int peerSlot, char* out, int outLen) const {
    if (!out || outLen <= 0) return false;
    out[0] = '\0';
    if (peerSlot < 0 || peerSlot >= kMaxPeers) return false;
    const uint32_t hConn = peerConns_[peerSlot].load();
    if (hConn == 0) return false;
    auto* sockets = SteamNetworkingSockets();
    if (!sockets) return false;
    SteamNetConnectionInfo_t info{};
    if (!sockets->GetConnectionInfo(static_cast<HSteamNetConnection>(hConn), &info)) return false;
    info.m_addrRemote.ToString(out, static_cast<size_t>(outLen), /*bWithPort*/false);
    return out[0] != '\0';
}

}  // namespace coop::net
