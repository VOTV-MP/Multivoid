// coop/net/session_bulk.h -- what a Session holds of the bulk transfer. A BulkState is one run's worker thread, the
// receiver the net thread feeds and the sender the game thread's tick drives; the BulkHub is the Session's one member,
// which builds a state at Start, hands it to the net thread and the game thread, and retires it at Stop.
//
// THREADS. Start runs before the net thread spawns. Route runs on the net thread. Tick, WorldChange and the sinks' calls
// run on the GAME thread. Stop runs on whichever thread stops the session (the timeline thread, the shutdown thread, the
// game thread): it only stops the worker and parks the state; the sinks' Aborted and the sender's callbacks are run by
// the game thread's next Tick (or the teardown that follows every stop), which also ends the state's life. A state is
// shared-owned, so a Tick already running when Stop parks it finishes on its own reference.
// Internal to the Session TUs (src tree, not include/): session.cpp needs the complete type for its destructor.

#pragma once

#include "coop/net/bulk/bulk_receive.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/session.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace coop::net {

struct BulkState {
    bulk::BulkWorker   worker;
    bulk::BulkReceiver receiver{bulk::Types(), worker};
    bulk::BulkSender   sender{bulk::Types(), worker};

    // The handles of connections the session closed, pushed from whichever thread closed one and drained by Tick,
    // which tells both halves on the game thread (the receiver's and the sender's disconnect are game-thread calls).
    std::mutex            closedMutex;
    std::vector<uint32_t> closed;
    std::atomic<bool>     closedPending{false};

    // The client's pre-proof drop is said once per connection: the handle it was last said for.
    std::atomic<uint32_t> preProofSaid{0};

    // Nothing for the tick to do: no closed connection, no outbox entry or worker result, no stream, no queued message.
    bool Idle() const { return !closedPending.load(std::memory_order_acquire) && receiver.Idle() && sender.Idle(); }
};

struct Session::BulkHub {
    void Start(Session& s);
    void Stop();
    void Route(Session& s, int peerSlot, uint32_t hConn, ReliableKind kind, const uint8_t* body, int len);
    void ConnClosed(uint32_t hConn);
    void Violation(Session& s, int slot, uint32_t hConn, bool flood, const char* what);
    void Tick();
    void WorldChange();
    void DropAtExit();

private:
    std::shared_ptr<BulkState> Live();
    void DrainEnding();

    std::mutex                              mu_;  // guards live_ and ending_
    std::shared_ptr<BulkState>              live_;
    std::vector<std::shared_ptr<BulkState>> ending_;  // stopped, their sinks not yet answered
    std::atomic<bool>                       liveFlag_{false};
    std::atomic<bool>                       endingOwed_{false};
};

}  // namespace coop::net
