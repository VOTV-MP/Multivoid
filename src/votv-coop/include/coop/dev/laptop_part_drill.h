// coop/dev/laptop_part_drill.h -- [dev] the base PC parts' drill (VOTVCOOP_LAPTOP_PART_DRILL): the parts are the host's.
// A peer walks to the PC with the director and carries, pulls or throws a part with its own presses while the other
// observes; the client judges its copies against the host's resting layout after each leg. The join, park and far arms,
// and the arms' reds, are named in config_registry_rows_dev_laptop_parts.inc. Off, each call is a latched string compare.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::laptop_part_drill {

void Tick(net::Session& session);
void OnDisconnect();

}  // namespace coop::dev::laptop_part_drill
