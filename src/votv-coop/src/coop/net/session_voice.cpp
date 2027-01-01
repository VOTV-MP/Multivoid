// coop/net/session_voice.cpp -- voice-frame send/receive for Session.
//
// Owns the unreliable voice STREAM (MsgType::VoiceFrame): the game-thread fan-out send
// (SendVoiceFrame -- GNS send APIs are thread-safe, the SendReliable calling convention), the
// receive-side inbox store (StoreVoiceFrame, net thread, called from HandleMessage's case) and
// the game-thread batch drain (DrainVoiceFrames). A per-sender FIFO STREAM, not the newest-wins
// pose model: every arrival queues, and ordering and loss live in the per-payload voice seq at
// the jitter buffer (coop/voice/voice_playback). The inbox is per-slot fixed rings, with
// per-sender overflow fairness. No net-thread heap alloc while nobody is muted; with somebody
// muted the mute gate copies the sender's id for each frame (at most about 50 a second a
// speaker), which is accepted. Mutex discipline: no two locks are held at once
// (voiceInboxMutex_ here, the gate's own inside the hook).

#include "coop/net/packet_header.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"

#include <steam/steamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>

#include <cstring>
#include <mutex>

namespace coop::net {

bool Session::SendVoiceFrame(const VoiceFramePayload& frame) {
    if (frame.opusLen > kVoiceMaxOpusBytes) return false;
    VoiceFramePayload out = frame;  // the host's own frame, as the radio rules (coop/net/radio_relay) let it go
    if (cfg_.role == Role::Host && radioRelay_.Take(out) == RadioRelay::Pass::Drop) return false;
    const int bodyLen = kVoiceFrameHeadBytes + out.opusLen;
    const int total = static_cast<int>(sizeof(PacketHeader)) + bodyLen;
    const uint32_t seq = sendSeq_.fetch_add(1);

    auto* sockets = SteamNetworkingSockets();
    auto* utils = SteamNetworkingUtils();

    bool anySuccess = false;
    for (int i = 0; i < kMaxPeers; ++i) {
        const uint32_t hConn = peerConns_[i].load();
        if (hConn == 0) continue;
        if (!IsSlotWorldReady(i)) continue;  // a menu-mode joiner has no listener yet
        SteamNetworkingMessage_t* msg = utils->AllocateMessage(total);
        if (!msg) continue;
        auto* buf = static_cast<uint8_t*>(msg->m_pData);
        auto* hdr = reinterpret_cast<PacketHeader*>(buf);
        WriteHeader(*hdr, MsgType::VoiceFrame, seq, ownEpoch_);
        std::memcpy(buf + sizeof(PacketHeader), &out, bodyLen);
        msg->m_conn = hConn;
        msg->m_nFlags = k_nSteamNetworkingSend_UnreliableNoDelay;
        int64 outMsgNum = 0;
        sockets->SendMessages(1, &msg, &outMsgNum, /*bDeleteFailedMessages*/true);
        if (outMsgNum >= 0) {
            net_stats::AddSent(static_cast<uint32_t>(total));
            // Voice is the one unreliable stream sent off the net thread, so it is also the only
            // one that can fill a connection between two anchors; counting it keeps the headroom
            // estimate from reading low. The send-rate counter beside it is an atomic for the same
            // reason -- this is the one unreliable producer that is not the net thread.
            admission_.NoteHanded(i, total);
            rateControl_.NoteUnreliableQueued(i, total);
            anySuccess = true;
        }
    }
    return anySuccess;
}

void Session::StoreVoiceFrame(int routeSlot, int peerSlot, const void* data, int len) {
    const int minLen = static_cast<int>(sizeof(PacketHeader)) + kVoiceFrameHeadBytes;
    if (len < minLen) return;
    if (routeSlot < 0 || routeSlot >= kMaxPeers) return;  // ring index safety
    const int bodyLen = len - static_cast<int>(sizeof(PacketHeader));
    VoiceFrameMsg vm{};
    vm.senderSlot = static_cast<int8_t>(routeSlot);
    const int copyLen = bodyLen > static_cast<int>(sizeof(vm.frame))
                            ? static_cast<int>(sizeof(vm.frame)) : bodyLen;
    std::memcpy(&vm.frame, static_cast<const uint8_t*>(data) + sizeof(PacketHeader), copyLen);
    if (vm.frame.opusLen > kVoiceMaxOpusBytes ||
        kVoiceFrameHeadBytes + vm.frame.opusLen > bodyLen)
        return;  // truncated/poisoned datagram
    const bool toy = (vm.frame.flags & kVoiceFlagToy) != 0;
    if (toy && (vm.frame.flags & kVoiceFlagRadio) != 0) return;  // a toy's voice is never radio
    // A muted player's frame is neither stored nor relayed, so the host does not hear it either. A stop marker,
    // a frame with no audio bytes, passes so that a receiver ends a burst it began; the stop FLAG is the sender's
    // word and does not count. MTA relays nothing of a voice-muted player, its end packet included (CGame.cpp:3934).
    if (cfg_.role == Role::Host && hooks_.voiceMuted && hooks_.voiceMuted(*this, peerSlot, vm.frame.opusLen == 0))
        return;
    // A toy's frame passes only from a player whose toy plays; a stop marker always passes.
    if (cfg_.role == Role::Host && toy && vm.frame.opusLen != 0 && hooks_.toyPlays && !hooks_.toyPlays(peerSlot))
        return;
    // The radio rules (coop/net/radio_relay): the flag cleared, a jammed radio frame neither stored nor relayed.
    RadioRelay::Pass pass = RadioRelay::Pass::AsSent;
    if (cfg_.role == Role::Host) pass = radioRelay_.Take(vm.frame);
    if (pass == RadioRelay::Pass::Drop) return;
    {
        std::lock_guard<std::mutex> lk(voiceInboxMutex_);
        VoiceSlotRing& r = voiceRings_[toy ? kMaxPeers + routeSlot : routeSlot];
        if (r.tail - r.head >= static_cast<uint32_t>(kVoiceRingPerSlot))
            ++r.head;  // full: shed THIS sender's oldest frame only
        r.ring[r.tail % kVoiceRingPerSlot] = vm;
        ++r.tail;
    }
    // Host relay: every other client hears this speaker (receiver-side
    // attenuation silences out-of-range audio; see the MsgType doc).
    if (cfg_.role != Role::Host) return;
    if (pass != RadioRelay::Pass::Cleared) {
        RelayUnreliableToOtherClients(peerSlot, data, len);
        return;
    }
    // The flag was cleared, so the relayed datagram is rebuilt: the sender's header, then the checked head and audio of the parsed
    // frame, never `len` bytes of the datagram as sent.
    uint8_t cleared[sizeof(PacketHeader) + sizeof(VoiceFramePayload)];
    const int clearedBody = kVoiceFrameHeadBytes + vm.frame.opusLen;
    std::memcpy(cleared, data, sizeof(PacketHeader));
    std::memcpy(cleared + sizeof(PacketHeader), &vm.frame, clearedBody);
    RelayUnreliableToOtherClients(peerSlot, cleared, static_cast<int>(sizeof(PacketHeader)) + clearedBody);
}

int Session::DrainVoiceFrames(VoiceFrameMsg* out, int maxCount) {
    int n = 0;
    std::lock_guard<std::mutex> lk(voiceInboxMutex_);
    for (int ring = 0; ring < 2 * kMaxPeers && n < maxCount; ++ring) {
        VoiceSlotRing& r = voiceRings_[ring];
        while (r.head != r.tail && n < maxCount) {
            out[n++] = r.ring[r.head % kVoiceRingPerSlot];
            ++r.head;
        }
    }
    return n;
}

}  // namespace coop::net
