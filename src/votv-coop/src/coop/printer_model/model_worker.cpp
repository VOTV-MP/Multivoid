// coop/printer_model/model_worker.cpp -- see coop/printer_model/model_worker.h.

#include "coop/printer_model/model_worker.h"

#include "ue_wrap/core/log.h"

#include <windows.h>  // SetThreadPriority

#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace coop::printer_model::worker {
namespace {

struct State {
    std::mutex mu;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs, done;  // under mu
    bool started = false, stop = false;            // under mu
};

// Never destroyed: the detached thread may still be in a job when the process's statics go.
State& Shared() {
    static State* const state = new State;
    return *state;
}

void Run() {
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    State& s = Shared();
    std::unique_lock<std::mutex> lk(s.mu);
    for (;;) {
        s.wake.wait(lk, [&s] { return s.stop || !s.jobs.empty(); });
        if (s.stop) return;
        std::function<void()> job = std::move(s.jobs.front());
        s.jobs.pop_front();
        lk.unlock();
        Guarded(job);
        job = nullptr;  // what it holds goes off the lock
        lk.lock();
    }
}

}  // namespace

void Post(std::function<void()> job) {
    State& s = Shared();
    {
        std::lock_guard<std::mutex> lk(s.mu);
        if (s.stop) return;
        s.jobs.push_back(std::move(job));
        if (!s.started) {
            s.started = true;
            std::thread(&Run).detach();
        }
    }
    s.wake.notify_one();
}

void Guarded(const std::function<void()>& step) {
    try {
        step();
    } catch (const std::exception& e) {
        UE_LOGE("printer_model: a worker job ended with %s", e.what());
    }
}

void PostDone(std::function<void()> done) {
    State& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    s.done.push_back(std::move(done));
}

void Drain() {
    State& s = Shared();
    std::deque<std::function<void()>> ready;
    {
        std::lock_guard<std::mutex> lk(s.mu);
        if (s.done.empty()) return;
        ready.swap(s.done);
    }
    for (const std::function<void()>& done : ready) done();
}

void Stop() {
    State& s = Shared();
    {
        std::lock_guard<std::mutex> lk(s.mu);
        s.stop = true;
    }
    s.wake.notify_all();
}

}  // namespace coop::printer_model::worker
