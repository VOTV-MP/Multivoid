#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct LaptopEquipmentStatePayload;
struct LaptopEquipmentIntentPayload;
struct LaptopEquipmentAnswerPayload;
}

namespace coop::laptop_parts {

void Tick(net::Session& session);
void SendJoinState(net::Session& session, int slot);
void OnState(const net::LaptopEquipmentStatePayload& state);
void OnIntent(net::Session& session, uint8_t slot, const net::LaptopEquipmentIntentPayload& intent);
void OnAnswer(const net::LaptopEquipmentAnswerPayload& answer);
void OnPeerLeft(int slot);
void OnDisconnect();

bool WantsClientUse(void* player);
bool ClientUse(net::Session& session, void* player);
bool ClientThrow(net::Session& session);
bool ClientHasRequestedHold();
bool ClientHasLayout();
int HolderOf(void* actor);
bool ClientUseTraceHitsPart(uint8_t slot, uint8_t part);

}  // namespace coop::laptop_parts
