// coop/net/bulk/bulk_worker.h -- the one thread that does the bulk transfer's heavy work, so the net thread and the
// game thread never run a CRC, an inflate, a deflate or a sink's disk write. A RECEIVE job takes a whole stream's
// bytes: inflate into exactly the announced raw size (miniz tinfl; the raw bound is the bomb bound), the CRC over
// the raw bytes, then the type's Validate. A SEND job takes a whole stream before its Begin: the CRC, and the
// deflate (miniz level 1) when the type allows it and the deflated form is worth sending.
//
// Three queues: receive jobs first (lowest priority number first, FIFO within one, so the Save goes before a
// Picture), then send jobs the same way, then ENCODE jobs (coop/net/bulk/picture_encode.h), which run only when no
// receive, send or discard waits. Receive and send are bounded by the open streams (one per type per connection
// each way). A job catches every exception: bad_alloc is Busy, anything else a sink refusal. The Session owns the worker:
// Start in Session::Start, Stop in Session::Stop. Stop sets the stop flag, wakes the thread and JOINS it: the running
// job finishes, queued jobs do not run and are destroyed there; the receiver and sender then end the streams those
// jobs stood for (their EndAll). No bulk object may be destroyed before the worker is stopped: a finishing job calls
// back into the object that submitted it.

#pragma once

#include "coop/net/bulk/bulk_types.h"
#include "coop/net/bulk/picture_encode.h"

#include <atomic>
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
    bool                   skipCrc = false;  // dev red (bulk_crc_skip): the CRC is not compared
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

// The two jobs' work as pure functions, so they run the same on the worker and in the selftest. `stopping` (the worker's
// own flag) is read between the inflate, the CRC and the sink's Validate: a stop ends the job there as Leaving, so a
// 128 MiB stream does not make Stop wait out its CRC and a disk write.
ReceiveOutcome ProcessReceive(ReceiveJob& job, const std::atomic<bool>* stopping = nullptr);
SendOutcome ProcessSend(const SendJob& job);

class BulkWorker {
public:
    ~BulkWorker();

    // A buffer at least this big, handed to Discard, is freed on the worker's thread.
    static constexpr size_t kDiscardMinBytes = 1u << 20;

    // Starts the thread. False when it is already running or the thread could not start; Failed() then reads true until
    // the next successful Start, and the receiver and sender refuse every stream busy meanwhile.
    bool Start();
    bool Failed() const { return startFailed_.load(std::memory_order_acquire); }
    // Stop flag, wake, join; queued jobs are destroyed unrun. Safe when never started or already stopped; a later
    // Start begins a fresh run.
    void Stop();

    void SubmitReceive(ReceiveJob&& job);
    void SubmitSend(SendJob&& job);
    // An encode job: it waits behind every receive and send job. Its result is posted for the game thread to take.
    void SubmitEncode(EncodeJob&& job);
    // The oldest finished encode result, false when none: the game thread drains it each tick. Stop drops the ones not taken.
    bool TakeEncoded(EncodeResult& out);
    // A large buffer to free off the caller's thread (the game thread's tick, the net thread): taken only when it is at
    // least kDiscardMinBytes and the worker is running; otherwise it stays with the caller.
    void Discard(Bytes&& buffer);

    // Runs the next queued job on the CALLING thread; false when none is queued. For a worker whose thread was
    // never started (the selftest drives the record machine with it, so each result lands at a fixed moment).
    bool RunOne();

    // Jobs queued or running, encode jobs included (a buffer to discard and a result not yet taken are not jobs).
    size_t Pending() const;

private:
    friend struct SelftestAccess;  // the boot selftest stands a worker in its start-failure state
    void Loop_();
    bool RunNext_(std::unique_lock<std::mutex>& lk);

    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::deque<ReceiveJob>  receive_;
    std::deque<SendJob>     send_;
    std::deque<EncodeJob>   encode_;
    std::deque<EncodeResult> encoded_;
    std::deque<Bytes>       garbage_;
    std::thread             thread_;
    bool                    stop_ = false;
    size_t                  running_ = 0;
    std::atomic<bool>       stopping_{false};
    std::atomic<bool>       startFailed_{false};
};

// The worker the session runs, for the game thread's customers (the host's picture encode): Set by the session when it
// starts a run and cleared when it stops one. Submit is false when no worker is running or it failed to start; Take is the
// oldest finished result, false when none. Game thread.
void SetCurrentWorker(BulkWorker* worker);
bool SubmitEncode(EncodeJob&& job);
bool TakeEncoded(EncodeResult& out);

}  // namespace coop::net::bulk
