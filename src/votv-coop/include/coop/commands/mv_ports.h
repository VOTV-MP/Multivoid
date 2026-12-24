// coop/commands/mv_ports.h -- what the handlers of `/mv` ask the host for, handed in by whoever registers them: the
// production registry gives the real permission host, the selftest gives fakes that record what they receive.

#pragma once

#include "coop/commands/command_targets.h"
#include "coop/permissions/permission_host.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace coop::commands::mv {

struct Ports {
    // A running hosted session: every leaf acts only inside one.
    bool (*hosted)() = nullptr;
    // One edit of one holder: the host's Apply.
    coop::permissions::host::ApplyResult (*apply)(const coop::permissions::HolderKey&,
        const std::function<bool(coop::permissions::Model&, std::string*)>&, bool callerIsOwner,
        const std::vector<std::string>& nodes, const coop::permissions::Action&) = nullptr;
    // The host's Reload; an empty answer means no hosted session.
    std::vector<std::string> (*reload)(const std::string& actorId) = nullptr;
    // The live model and whether it is the empty one of a store that did not load; read within one
    // handler call, never kept.
    const coop::permissions::Model& (*live)() = nullptr;
    bool (*storeBroken)() = nullptr;
    // The words that model is refused with when it is empty because the store is sealed out, "" when it is not.
    std::string_view (*sealedRefusal)() = nullptr;
    // The nick a seen-players record holds for an id, to name an offline player; empty when none.
    std::string (*recordNick)(std::string_view id) = nullptr;
    // The answer in force for a player on a node (`host::Allows`), which `rights` asks again after its edit.
    // Null: nothing is asked.
    bool (*allows)(std::string_view playerId, std::string_view node, bool defaultGranted, bool owner) = nullptr;
    // The host holds kAdminLogNode: production `host::Allows(LocalGuid(), kAdminLogNode, false,
    // /*owner=*/true)` (the owner unless it denied itself), in command_sync.cpp's RealMvPorts.
    bool (*hostHoldsLog)() = nullptr;
    // `info`'s clock: the expired marks and the weight rule.
    int64_t (*now)() = nullptr;
    // One reply line to a caller, now or later (a seated player, or the host's own feed).
    void (*notify)(const Caller& to, std::string_view line) = nullptr;
};

}  // namespace coop::commands::mv
