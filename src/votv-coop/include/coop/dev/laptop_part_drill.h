#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::laptop_part_drill {

void Tick(net::Session& session);
void OnDisconnect();

}  // namespace coop::dev::laptop_part_drill
