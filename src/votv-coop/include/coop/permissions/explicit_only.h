// coop/permissions/explicit_only.h -- the nodes a wildcard never gives or takes: only an entry that names the node does.
// For a right whose holder can change what every player may do, so a `*` given for something else must not carry it, and
// only the host newly gives it (coop/permissions/permission_edit). Engine-free.
#pragma once

#include <string_view>

namespace coop::permissions {

// Turning the co-op cheats on and off, and choosing who may use them.
inline constexpr const char* kCheatsSwitchNode = "multivoid.set.cheats";

inline constexpr const char* kExplicitOnly[] = {kCheatsSwitchNode};

// Dev: while on, a wildcard opens these nodes too (a drill's red arm).
void DevWildcardOpensExplicit(bool on);

// `node` is compared as given: lower-case, as Evaluate holds it.
inline constexpr bool IsExplicitOnly(std::string_view node) {
    for (const char* only : kExplicitOnly)
        if (node == only) return true;
    return false;
}

}  // namespace coop::permissions
