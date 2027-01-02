// coop/items/money_counts_detail.h -- what the count (money_counts.cpp) gives its seams (money_counts_seams.cpp, which defines
// money_counts::Install) beside the public header. Co-located private header.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::money_counts::detail {

// Keeps the session and, once per process, registers for the world's change.
void Bind(coop::net::Session* session);
// The session kept, null before Bind.
coop::net::Session* Bound();

}  // namespace coop::money_counts::detail
