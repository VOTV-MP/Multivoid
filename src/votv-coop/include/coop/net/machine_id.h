// coop/net/machine_id.h -- the net side's binding of a file to this Windows install, so that a copy of it on
// another PC is told apart. The machine id itself is read by coop/mod_data/this_pc.

#pragma once

#include <string>

namespace coop::net::machine_id {

// The value a file holds to say it was made on this PC (coop/net/identity_crypto's binding of
// this_pc::MachineId): "none" when the id cannot be read. Never logged. Any thread.
std::string Binding();

}  // namespace coop::net::machine_id
