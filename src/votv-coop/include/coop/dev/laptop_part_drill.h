#pragma once

namespace coop::net {
class Session;
struct LaptopEquipmentStatePayload;
}

namespace coop::dev::laptop_part_drill {

void Tick(net::Session& session);
void OnLayoutApplied(const net::LaptopEquipmentStatePayload& state);
void OnDisconnect();

}  // namespace coop::dev::laptop_part_drill
