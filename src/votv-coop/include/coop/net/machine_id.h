// coop/net/machine_id.h -- which Windows install this is, read from the registry: what a file of the mod's
// is bound to, so that a copy of it on another PC is told apart.

#pragma once

#include <string>

namespace coop::net::machine_id {

// HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid through the 64-bit registry view, as ASCII. Empty when
// it cannot be read (or is not ASCII, which a GUID never is). Never logged. Any thread.
std::string Read();

// The value a file holds to say it was made on this PC (coop/net/identity_crypto's binding of Read's id):
// "none" when the id cannot be read. Never logged. Any thread.
std::string Binding();

}  // namespace coop::net::machine_id
