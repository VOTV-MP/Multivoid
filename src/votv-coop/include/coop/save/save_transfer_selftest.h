// coop/save/save_transfer_selftest.h -- the boot selftest of the Save type's sink: which refusals fail a join and which
// leave it alone. Run once per process (the first call runs it, later ones return its verdict), no game and no network.

#pragma once

namespace coop::save_transfer {

// True when every check passed; prints "save_transfer selftest: ALL PASS (N checks)", or one "save_transfer selftest
// FAIL: <what>" per failing check (each with its scenario's held log lines) and a summary at ERROR. Run at boot, before
// any join arms the client state.
bool RunSelftest();

}  // namespace coop::save_transfer
