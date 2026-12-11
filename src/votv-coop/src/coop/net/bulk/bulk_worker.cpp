// coop/net/bulk/bulk_worker.cpp -- see coop/net/bulk/bulk_worker.h.

#include "coop/net/bulk/bulk_worker.h"

#include "coop/net/crc32.h"
#include "ue_wrap/core/log.h"

#include "miniz.h"

#include <exception>
#include <new>
#include <system_error>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>  // SetThreadPriority

namespace coop::net::bulk {
namespace {

// A stream under this is sent raw: the deflate of a few bytes never wins its 7/8.
constexpr size_t kDeflateMinBytes = 4096;

// Inflates `in` (raw deflate, no header) into exactly `rawBytes`: the stream must end where the announced size
// ends and use every input byte. The output is written only inside `out`, so a stream that claims more than it
// announced stops there instead of growing.
bool Inflate(const Bytes& in, uint32_t rawBytes, Bytes& out) {
    if (rawBytes == 0 || in.empty()) return false;
    out.resize(rawBytes);
    tinfl_decompressor d;
    tinfl_init(&d);
    size_t inLen = in.size();
    size_t outLen = rawBytes;
    const tinfl_status st = tinfl_decompress(&d, in.data(), &inLen, out.data(), out.data(), &outLen,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    return st == TINFL_STATUS_DONE && inLen == in.size() && outLen == rawBytes;
}

}  // namespace

ReceiveOutcome ProcessReceive(ReceiveJob& job, const std::atomic<bool>* stopping) {
    ReceiveOutcome out;
    const auto halted = [stopping] { return stopping && stopping->load(std::memory_order_relaxed); };
    try {
        Bytes inflated;
        const Bytes* raw = &job.bytes;
        if (job.deflated) {
            if (!Inflate(job.bytes, job.rawBytes, inflated)) {
                out.reason = Reason::Inflate;
                return out;
            }
            raw = &inflated;
            Bytes().swap(job.bytes);  // the deflated form is spent
        }
        if (halted()) {
            out.reason = Reason::Leaving;
            return out;
        }
        if (raw->size() != job.rawBytes ||
            (!job.skipCrc && coop::net::Crc32(raw->data(), raw->size()) != job.crc)) {
            out.reason = Reason::Crc;
            return out;
        }
        if (halted()) {
            out.reason = Reason::Leaving;
            return out;
        }
        out.result = job.spec->sink->Validate(job.ref, *raw);
        if (!out.result.ok) out.reason = Reason::SinkRefused;
    } catch (const std::bad_alloc&) {
        out = ReceiveOutcome{};
        out.reason = Reason::Busy;
    } catch (const std::exception& e) {
        UE_LOGE("bulk: stream %u type %u -- a receive job threw (%s)", job.ref.id, static_cast<unsigned>(job.ref.type),
                e.what());
        out = ReceiveOutcome{};
        out.reason = Reason::SinkRefused;
    } catch (...) {
        UE_LOGE("bulk: stream %u type %u -- a receive job threw", job.ref.id, static_cast<unsigned>(job.ref.type));
        out = ReceiveOutcome{};
        out.reason = Reason::SinkRefused;
    }
    return out;
}

SendOutcome ProcessSend(const SendJob& job) {
    SendOutcome out;
    try {
        const Bytes& raw = *job.raw;
        out.rawBytes = static_cast<uint32_t>(raw.size());
        out.crc = coop::net::Crc32(raw.data(), raw.size());
        out.wire = job.raw;
        if (job.allowDeflate && raw.size() >= kDeflateMinBytes) {
            // The deflated form is worth sending only when it is at most 7/8 of the raw, so the output buffer is
            // that size: a stream that does not fit it fails here and goes raw.
            const size_t cap = raw.size() / 8 * 7;
            Bytes packed(cap);
            const int flags = static_cast<int>(
                tdefl_create_comp_flags_from_zip_params(MZ_BEST_SPEED, -MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY));
            const size_t n = tdefl_compress_mem_to_mem(packed.data(), cap, raw.data(), raw.size(), flags);
            if (n != 0 && n <= cap) {
                packed.resize(n);
                out.wire = std::make_shared<const Bytes>(std::move(packed));
                out.deflated = true;
            }
        }
        if (job.corruptAfterCrc) {
            Bytes bent(*out.wire);
            if (!bent.empty()) bent[bent.size() / 2] ^= 0x01;
            out.wire = std::make_shared<const Bytes>(std::move(bent));
        }
        out.ok = true;
    } catch (...) {
        // A failed allocation or a compressor fault: the sender reads ok=false and refuses the stream busy.
        UE_LOGE("bulk: a send job threw (%zu raw bytes)", job.raw ? job.raw->size() : size_t{0});
        out = SendOutcome{};
    }
    return out;
}

BulkWorker::~BulkWorker() { Stop(); }

bool BulkWorker::Start() {
    std::lock_guard<std::mutex> lk(mu_);
    if (thread_.joinable()) return false;
    stop_ = false;
    stopping_.store(false, std::memory_order_release);
    startFailed_.store(false, std::memory_order_release);
    try {
        thread_ = std::thread([this] { Loop_(); });
    } catch (const std::system_error& e) {
        startFailed_.store(true, std::memory_order_release);
        UE_LOGE("bulk: the worker thread did not start (%s) -- every bulk stream is refused busy", e.what());
        return false;
    }
    // Below normal: a 128 MiB stream's CRC must not take the core the render thread wants.
    SetThreadPriority(thread_.native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
    return true;
}

void BulkWorker::Stop() {
    std::deque<ReceiveJob> dropRx;
    std::deque<SendJob> dropTx;
    std::deque<EncodeJob> dropEncode;
    std::deque<Bytes> dropGarbage;
    stopping_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
        dropRx.swap(receive_);
        dropTx.swap(send_);
        dropEncode.swap(encode_);
        dropGarbage.swap(garbage_);
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    // The queued jobs are destroyed here, off the lock and with the thread gone; so are the results the game thread did
    // not take, one of which the running job may have posted as it ended.
    std::deque<EncodeResult> dropEncoded;
    {
        std::lock_guard<std::mutex> lk(mu_);
        dropEncoded.swap(encoded_);
    }
}

void BulkWorker::SubmitEncode(EncodeJob&& job) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        encode_.push_back(std::move(job));
    }
    cv_.notify_one();
}

bool BulkWorker::TakeEncoded(EncodeResult& out) {
    std::lock_guard<std::mutex> lk(mu_);
    if (encoded_.empty()) return false;
    out = std::move(encoded_.front());
    encoded_.pop_front();
    return true;
}

void BulkWorker::Discard(Bytes&& buffer) {
    if (buffer.capacity() < kDiscardMinBytes) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (stop_ || !thread_.joinable()) return;
        garbage_.push_back(std::move(buffer));
    }
    cv_.notify_one();
}

void BulkWorker::SubmitReceive(ReceiveJob&& job) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        receive_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void BulkWorker::SubmitSend(SendJob&& job) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        send_.push_back(std::move(job));
    }
    cv_.notify_one();
}

size_t BulkWorker::Pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return receive_.size() + send_.size() + encode_.size() + running_;
}

bool BulkWorker::RunOne() {
    std::unique_lock<std::mutex> lk(mu_);
    return RunNext_(lk);
}

// Takes the next job under `lk`, runs it with the lock released, and leaves `lk` held again. The lowest priority
// number goes first and a tie keeps arrival order; every receive job outranks every send job.
bool BulkWorker::RunNext_(std::unique_lock<std::mutex>& lk) {
    if (!receive_.empty()) {
        size_t best = 0;
        for (size_t i = 1; i < receive_.size(); ++i)
            if (receive_[i].spec->priority < receive_[best].spec->priority) best = i;
        ReceiveJob job = std::move(receive_[best]);
        receive_.erase(receive_.begin() + static_cast<std::ptrdiff_t>(best));
        ++running_;
        lk.unlock();
        ReceiveOutcome out = ProcessReceive(job, &stopping_);
        if (job.done) {
            try {
                job.done(std::move(out));
            } catch (...) {
                UE_LOGE("bulk: stream %u -- a receive job's completion threw", job.ref.id);
            }
        }
        lk.lock();
        --running_;
        return true;
    }
    if (!send_.empty()) {
        size_t best = 0;
        for (size_t i = 1; i < send_.size(); ++i)
            if (send_[i].priority < send_[best].priority) best = i;
        SendJob job = std::move(send_[best]);
        send_.erase(send_.begin() + static_cast<std::ptrdiff_t>(best));
        ++running_;
        lk.unlock();
        SendOutcome out = ProcessSend(job);
        if (job.done) {
            try {
                job.done(std::move(out));
            } catch (...) {
                UE_LOGE("bulk: a send job's completion threw");
            }
        }
        lk.lock();
        --running_;
        return true;
    }
    if (!garbage_.empty()) {
        Bytes dead = std::move(garbage_.front());
        garbage_.pop_front();
        lk.unlock();
        Bytes().swap(dead);  // the free runs here, off the lock and off the game thread
        lk.lock();
        return true;
    }
    // Only now: nothing to receive, send or free. An encode that is running while one of those arrives yields between ladder steps.
    if (!encode_.empty()) {
        EncodeJob job = std::move(encode_.front());
        encode_.pop_front();
        ++running_;
        lk.unlock();
        // Between ladder steps the job gives the thread up when a receive or send job has arrived (one lock, taken here, not held).
        const YieldFn yieldNow = [this] {
            std::lock_guard<std::mutex> peek(mu_);
            return !receive_.empty() || !send_.empty();
        };
        EncodeResult out = ProcessEncodeSteps(job, &stopping_, yieldNow);
        if (out.end == EncodeResult::End::Yielded) {   // back at the FRONT, its state kept in the job: it carries on after them
            lk.lock();
            encode_.push_front(std::move(job));
            --running_;
            return true;
        }
        Bytes().swap(job.pixels);  // the readback is spent
        lk.lock();
        encoded_.push_back(std::move(out));
        --running_;
        return true;
    }
    return false;
}

void BulkWorker::Loop_() {
    std::unique_lock<std::mutex> lk(mu_);
    while (!stop_) {
        if (RunNext_(lk)) continue;
        cv_.wait(lk, [this] { return stop_ || !receive_.empty() || !send_.empty() || !garbage_.empty() || !encode_.empty(); });
    }
}

// The worker the session runs: the game thread submits a picture's encode to it and takes the results (the sender's own
// SetCurrentSender is the same shape). The state that holds the worker outlives every game-thread call until the tick that
// retires it.
namespace {
std::atomic<BulkWorker*> g_currentWorker{nullptr};
}

void SetCurrentWorker(BulkWorker* worker) { g_currentWorker.store(worker); }

bool SubmitEncode(EncodeJob&& job) {
    BulkWorker* const w = g_currentWorker.load();
    if (!w || w->Failed()) return false;
    w->SubmitEncode(std::move(job));
    return true;
}

bool TakeEncoded(EncodeResult& out) {
    BulkWorker* const w = g_currentWorker.load();
    return w && w->TakeEncoded(out);
}

}  // namespace coop::net::bulk
