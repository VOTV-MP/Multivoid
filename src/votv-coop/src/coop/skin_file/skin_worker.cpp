// coop/skin_file/skin_worker.cpp -- see coop/skin_file/skin_worker.h. The shape of coop/printer_model/model_worker.

#include "coop/skin_file/skin_worker.h"

#include "ue_wrap/core/log.h"

#include <windows.h>  // SetThreadPriority

#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace coop::skin_file::worker {
namespace {

struct State {
    std::mutex mu;
    std::condition_variable wake;
    std::deque<std::function<void()>> make, library;  // under mu
    bool started = false;                             // under mu
    std::atomic<bool> stop{false};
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
        s.wake.wait(lk, [&s] { return s.stop.load() || !s.make.empty() || !s.library.empty(); });
        if (s.stop.load()) return;
        std::deque<std::function<void()>>& jobs = s.make.empty() ? s.library : s.make;
        std::function<void()> job = std::move(jobs.front());
        jobs.pop_front();
        lk.unlock();
        try {
            job();
        } catch (const std::exception& e) {
            UE_LOGE("skin_file: a worker job ended with %s", e.what());
        }
        job = nullptr;  // what it holds goes off the lock
        lk.lock();
    }
}

}  // namespace

void Post(Queue queue, std::function<void()> job) {
    State& s = Shared();
    {
        std::lock_guard<std::mutex> lk(s.mu);
        if (s.stop.load()) return;
        (queue == Queue::Make ? s.make : s.library).push_back(std::move(job));
        if (!s.started) {
            s.started = true;
            std::thread(&Run).detach();
        }
    }
    s.wake.notify_one();
}

void Stop() {
    State& s = Shared();
    {
        std::lock_guard<std::mutex> lk(s.mu);
        s.stop.store(true);
    }
    s.wake.notify_one();
}

bool Stopping() { return Shared().stop.load(); }

const std::atomic<bool>& StopFlag() { return Shared().stop; }

}  // namespace coop::skin_file::worker
