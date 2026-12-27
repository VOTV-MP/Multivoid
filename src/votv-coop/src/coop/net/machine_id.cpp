// coop/net/machine_id.cpp -- see coop/net/machine_id.h.

#include "coop/net/machine_id.h"

#include "identity_crypto.h"
#include "coop/mod_data/this_pc.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace coop::net::machine_id {

std::string Binding() {
    std::string id = coop::this_pc::MachineId();
    const std::string bound = identity_crypto::BindingValue(id);
    if (!id.empty()) ::SecureZeroMemory(&id[0], id.size());
    return bound;
}

}  // namespace coop::net::machine_id
