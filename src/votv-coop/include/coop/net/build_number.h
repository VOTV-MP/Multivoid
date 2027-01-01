// coop/net/build_number.h -- the build number of the version pair (game target + build).
//
// Two peers must carry the same value to share a lobby; the check is byte equality per lobby, an
// older cohort keeps playing among itself. Bumped on every wire change and on every release. Alone
// in its header because a bump compiles every file that includes it: include it where the number is
// read, never in a header that many files include. CMakeLists.txt, .github/ci/ledger_lib.ps1 and
// server/src/version_gate.rs read the line below as text.

#pragma once

#include <cstdint>

namespace coop::net {

inline constexpr uint16_t kProtocolVersion = 449;

}  // namespace coop::net
