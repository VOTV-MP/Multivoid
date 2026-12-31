// coop/net/session_rpg.cpp -- the RPG pose stream's half of Session (session.h).
// RPG poses cross the game thread on the same per-occupant stores as hand poses, but relay only after judgement.
#include "coop/net/session.h"

#include "coop/net/packet_header.h"
#include "coop/net/rpg_pose_receive.h"

#include <steam/steamnetworkingsockets.h>

#include <mutex>

namespace coop::net {

int Session::SendIntervalMs() const {
    return cfg_.sendHz > 0 ? (1000 + cfg_.sendHz - 1) / cfg_.sendHz : 33;
}

bool Session::SendRpgPose(int shooter, int to, const RpgPoseBody& pose) {
    if (to < 0 || to >= kMaxPeers || !IsSlotWorldReady(to)) return false;
    const uint32_t conn = peerConns_[to].load();
    auto* sockets = SteamNetworkingSockets();
    if (!conn || !sockets) return false;
    RpgPosePacket packet{};
    WriteHeader(packet.header, MsgType::RpgPose, sendSeq_.fetch_add(1), ownEpoch_);
    if (role() == Role::Host) {
        packet.header.senderSlot = static_cast<uint8_t>(shooter);
        packet.header.originContext = originContext_.Stamp(shooter);
    }
    packet.body = pose;
    const int bytes = RpgPacketBytes(pose.count);
    if (sockets->SendMessageToConnection(conn, &packet, bytes, k_nSteamNetworkingSend_UnreliableNoDelay, nullptr) !=
        k_EResultOK) return false;
    net_stats::AddSent(static_cast<uint32_t>(bytes));
    admission_.NoteHanded(to, bytes);
    rateControl_.NoteUnreliableQueued(to, bytes);
    return true;
}

bool Session::TakeRpgPose(int shooter, int group, RpgPoseBody& out) {
    std::lock_guard<std::mutex> lock(remoteMutex_);
    return origin_[shooter].rpg[group].Take(out);
}

}  // namespace coop::net
