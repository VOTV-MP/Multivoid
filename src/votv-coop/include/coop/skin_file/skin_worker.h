// coop/skin_file/skin_worker.h -- the one thread that reads, checks and builds skin files, for the library and the
// maker. The maker's jobs run before the library's, so a skin asked for does not wait out a long folder. It starts at the
// first job and runs below normal priority. A job touches no engine object and no game-thread state. The thread is
// detached and its state is never destroyed: the process may end under a job.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>

namespace coop::skin_file::worker {

enum class Queue : uint8_t { Make, Library };

// Queues one job; an exception a job throws is logged and ends that job alone. Nothing after Stop. Any thread.
void Post(Queue queue, std::function<void()> job);

// Tells the thread to end; nothing is joined, and queued jobs do not run. Any thread.
void Stop();

// Whether Stop was called: a job that reads many files asks between them. Any thread.
bool Stopping();

// The flag Stop sets, for work that looks at it itself. Any thread.
const std::atomic<bool>& StopFlag();

}  // namespace coop::skin_file::worker
