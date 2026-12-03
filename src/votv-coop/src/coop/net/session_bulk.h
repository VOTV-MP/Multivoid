// coop/net/session_bulk.h -- what a Session holds of the bulk transfer: its worker thread, the receiver the net thread
// feeds, the sender the game thread's tick drives, and the connections that closed since the last tick.
// Internal to the Session TUs (src tree, not include/): session.cpp needs the complete type for its destructor.

#pragma once

#include "coop/net/bulk/bulk_receive.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/session.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace coop::net {

struct Session::BulkState {
    bulk::BulkWorker   worker;
    bulk::BulkReceiver receiver{bulk::Types(), worker};
    bulk::BulkSender   sender{bulk::Types(), worker};

    // The handles of connections the session closed, pushed from whichever thread closed one and drained by TickBulk,
    // which tells both halves on the game thread (the receiver's and the sender's disconnect are game-thread calls).
    std::mutex            closedMutex;
    std::vector<uint32_t> closed;

    // The client's pre-proof drop is said once per connection: the handle it was last said for.
    std::atomic<uint32_t> preProofSaid{0};
};

}  // namespace coop::net
