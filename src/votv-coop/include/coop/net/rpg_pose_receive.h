#pragma once

// One received RPG pose packet: its checks, and its way into the shooter's store. It knows no session; the receive path
// (session_receive.cpp) says who sent it and holds the store's lock. Net thread.
#include "coop/net/protocol.h"
#include "coop/net/stream_slot.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {

constexpr int kRpgPacketFixedBytes = sizeof(PacketHeader) + offsetof(RpgPoseBody, rockets);
constexpr int RpgPacketBytes(uint8_t count) {
    return kRpgPacketFixedBytes + count * static_cast<int>(sizeof(RpgRocketPose));
}

// False when the packet is malformed: counted, and said at the first and then at each doubling.
bool ReadRpgPose(const void* data, int len, bool fromClient, int shooter, RpgPosePacket& out);

// The pose into its group's store, newest wins. `fromHostGun`: the drill's lost and late samples go in on this one.
void OfferRpgPose(StreamSlot<RpgPoseBody>& store, uint32_t seq, const RpgPoseBody& pose, bool fromHostGun);

}  // namespace coop::net
