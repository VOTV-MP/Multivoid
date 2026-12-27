// coop/model_catalog/catalog_fetch.cpp -- see catalog_fetch.h. The threads' state is the shape of coop/skin_file/skin_worker.

#include "catalog_fetch.h"

#include "coop/net/http_client.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace coop::model_catalog::fetch {
namespace {

constexpr int kStepMs = 10000;                        // each of resolve, connect, send, receive
constexpr ULONGLONG kRefusalHoldMs = 10 * 60 * 1000;  // after a 403 or 429
constexpr int kFailuresToHold = 3;
constexpr int kPictureThreads = 3;

struct Queue {
    std::deque<std::function<void()>> jobs;
    std::condition_variable wake;
};

struct State {
    std::mutex mu;
    // All under mu.
    Queue lines[2];
    bool started = false;
    std::vector<Flag> asking;                 // the flags of the requests under way
    bool refused = false;
    ULONGLONG refusedAtMs = 0;
    int failures = 0;                         // transport failures in a row
    std::atomic<bool> stop{false};
};

// Never destroyed: a detached thread may still be in a job when the process's statics go.
State& Shared() {
    static State* const state = new State;
    return *state;
}

void Run(Line line) {
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    State& s = Shared();
    Queue& queue = s.lines[static_cast<size_t>(line)];
    std::unique_lock<std::mutex> lk(s.mu);
    for (;;) {
        queue.wake.wait(lk, [&] { return s.stop.load() || !queue.jobs.empty(); });
        if (s.stop.load()) return;
        std::function<void()> job = std::move(queue.jobs.front());
        queue.jobs.pop_front();
        lk.unlock();
        try {
            job();
        } catch (const std::exception& e) {
            UE_LOGE("model_catalog: a job ended with %s", e.what());
        }
        job = nullptr;  // what it holds goes off the lock
        lk.lock();
    }
}

void StartThreads() {
    try {
        std::thread(&Run, Line::Main).detach();
        for (int i = 0; i < kPictureThreads; ++i) std::thread(&Run, Line::Pictures).detach();
    } catch (const std::system_error& e) {
        UE_LOGE("model_catalog: a thread did not start (%s)", e.what());
    }
}

// mu held: a request with no answer, or one cut short.
Got Unanswered(State& s) {
    if (++s.failures == kFailuresToHold) UE_LOGW("model_catalog: the site does not answer, no more is asked for now");
    return Got::Failed;
}

}  // namespace

void Post(Line line, std::function<void()> job, bool first) {
    State& s = Shared();
    Queue& queue = s.lines[static_cast<size_t>(line)];
    {
        std::lock_guard<std::mutex> lk(s.mu);
        if (s.stop.load()) return;
        if (first) queue.jobs.push_front(std::move(job));
        else queue.jobs.push_back(std::move(job));
        if (!s.started) {
            s.started = true;
            StartThreads();
        }
    }
    queue.wake.notify_one();
}

void Stop() {
    State& s = Shared();
    {
        std::lock_guard<std::mutex> lk(s.mu);
        s.stop.store(true);
        for (const Flag& flag : s.asking) flag->store(true);
    }
    for (Queue& queue : s.lines) queue.wake.notify_all();
}

bool Stopping() { return Shared().stop.load(); }

void LiftHolds() {
    State& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    s.failures = 0;
    if (s.refused && ::GetTickCount64() - s.refusedAtMs >= kRefusalHoldMs) s.refused = false;
}

bool Refusing() {
    State& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.refused;
}

Reply Get(const address::Url& url, const Limits& limits, const std::string& etag, const Flag& stop) {
    static const coop::net::online_services::Contact kContact{"model catalog"};
    State& s = Shared();
    Reply reply;
    const Flag flag = stop ? stop : std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard<std::mutex> lk(s.mu);
        if (s.stop.load() || flag->load()) {
            reply.got = Got::Stopped;
            return reply;
        }
        if (s.refused) {
            reply.got = Got::Refused;
            return reply;
        }
        if (s.failures >= kFailuresToHold) return reply;   // a Failed with nothing asked
        s.asking.push_back(flag);
    }
    coop::net::http::Options options;
    options.timeoutMs = kStepMs;
    options.bodyCap = limits.cap;
    options.followRedirects = false;
    options.etag = etag;
    options.unpack = limits.unpack;
    options.totalMs = limits.totalMs;
    options.stop = flag.get();
    coop::net::http::Response response =
        coop::net::http::Request(kContact, url.hostPort, url.path, "GET", std::string(), options);

    std::lock_guard<std::mutex> lk(s.mu);
    s.asking.erase(std::find(s.asking.begin(), s.asking.end(), flag));
    if (flag->load()) {
        reply.got = Got::Stopped;
    } else if (!response.ok) {
        reply.got = Unanswered(s);
    } else if (response.status == 403 || response.status == 429) {
        s.failures = 0;
        if (!s.refused) UE_LOGW("model_catalog: the site refused with %d, no more is asked for now", response.status);
        s.refused = true;
        s.refusedAtMs = ::GetTickCount64();
        reply.got = Got::Refused;
    } else if (response.status == 200 && !response.complete) {
        if (response.body.size() >= limits.cap) reply.got = Got::TooBig;
        else reply.got = Unanswered(s);
    } else {
        s.failures = 0;
        if (response.status == 200) {
            reply.got = Got::Ok;
            reply.body = std::move(response.body);
            reply.etag = std::move(response.etag);
        } else if (response.status == 304 && !etag.empty()) {
            reply.got = Got::NotModified;
        } else if (response.status == 404) {
            reply.got = Got::NotThere;
        }
    }
    return reply;
}

}  // namespace coop::model_catalog::fetch
