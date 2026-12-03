// coop/net/bulk/bulk_worker.h -- the one thread that does the bulk transfer's heavy work, so the net thread and the
// game thread never run a CRC, an inflate, a deflate or a sink's disk write. A RECEIVE job takes a whole stream's
// bytes: inflate into exactly the announced raw size (miniz tinfl; the raw bound is the bomb bound), the CRC over
// the raw bytes, then the type's Validate. A SEND job takes a whole stream before its Begin: the CRC, and the
// deflate (miniz level 1) when the type allows it and the deflated form is worth sending.
//
// Two queues: receive jobs first (lowest priority number first, FIFO within one, so the Save goes before a
// Picture), then send jobs the same way. Each queue is bounded by the open streams (one per type per connection each
// way). A job catches every exception: bad_alloc is Busy, anything else a sink refusal. The Session owns the worker:
// Start in Session::Start, Stop in Session::Stop. Stop sets the stop flag, wakes the thread and JOINS it: the running
// job finishes, queued jobs do not run and are destroyed there; the receiver and sender then end the streams those
// jobs stood for (their EndAll). No bulk object may be destroyed before the worker is stopped: a finishing job calls
// back into the object that submitted it.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace coop::net::bulk {

// What a receive job concluded. `reason` Applied means the stream validated and `result` is the sink's product.
struct ReceiveOutcome {
    Reason reason = Reason::Applied;
    Result result;
};

struct ReceiveJob {
    StreamRef              ref;
    const TypeSpec*        spec = nullptr;
    bool                   deflated = false;
    uint32_t               rawBytes = 0;
    uint32_t               crc = 0;
    Bytes                  bytes;  // the stream as received: deflated or raw
    std::function<void(ReceiveOutcome&&)> done;  // runs on the worker thread
};

// What a send job concluded: the bytes to chunk (the raw buffer itself, or its deflate), and the CRC over the raw.
struct SendOutcome {
    bool     ok = false;  // false: an allocation failed
    bool     deflated = false;
    uint32_t crc = 0;
    uint32_t rawBytes = 0;
    BytesPtr wire;
};

struct SendJob {
    BytesPtr raw;
    bool     allowDeflate = false;
    bool     corruptAfterCrc = false;  // dev: flip one byte of the wire bytes after the CRC is taken
    uint8_t  priority = 0;
    std::function<void(SendOutcome&&)> done;  // runs on the worker thread
};

// The two jobs' work as pure functions, so they run the same on the worker and in the selftest.
ReceiveOutcome ProcessReceive(ReceiveJob& job);
SendOutcome ProcessSend(const SendJob& job);

class BulkWorker {
public:
    ~BulkWorker();

    // Starts the thread. False when it is already running or the thread could not start.
    bool Start();
    // Stop flag, wake, join; queued jobs are destroyed unrun. Safe when never started or already stopped; a later
    // Start begins a fresh run.
    void Stop();

    void SubmitReceive(ReceiveJob&& job);
    void SubmitSend(SendJob&& job);

    // Runs the next queued job on the CALLING thread; false when none is queued. For a worker whose thread was
    // never started (the selftest drives the record machine with it, so each result lands at a fixed moment).
    bool RunOne();

    size_t Pending() const;

private:
    void Loop_();
    bool RunNext_(std::unique_lock<std::mutex>& lk);

    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::deque<ReceiveJob>  receive_;
    std::deque<SendJob>     send_;
    std::thread             thread_;
    bool                    stop_ = false;
};

}  // namespace coop::net::bulk
