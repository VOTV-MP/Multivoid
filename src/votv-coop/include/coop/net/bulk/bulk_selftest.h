// coop/net/bulk/bulk_selftest.h -- the bulk transfer's boot selftest: the record machine driven through its fixed
// events with a sink that counts, and the sender and receiver wired to each other in memory. Run once per session
// start, no game and no network needed.

#pragma once

namespace coop::net::bulk {

// True when every check passed; prints "bulk selftest: ALL PASS (N checks)", or the failing checks.
bool RunSelftest();

}  // namespace coop::net::bulk
