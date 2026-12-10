// coop/items/fishing_sync.h -- host-authoritative fishing rod and line state.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct FishingIntentPayload;
struct FishingStatePayload;
struct FishingDestroyPayload;
}  // namespace coop::net

namespace coop::fishing_sync {

void Install(coop::net::Session* session);
void Tick(coop::net::Session& session);
void OnIntent(coop::net::Session& session, const coop::net::FishingIntentPayload& payload,
              uint8_t senderSlot);
void OnStateMsg(const coop::net::FishingStatePayload& payload, int senderPeerSlot);
void OnDestroyMsg(const coop::net::FishingDestroyPayload& payload, int senderPeerSlot);
void ReplayToSlot(int slot);
void OnPeerLeft(uint8_t slot);
void OnDisconnect();

}  // namespace coop::fishing_sync
