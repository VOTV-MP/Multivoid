// coop/printer_model/model_worker.h -- the module's one low-priority thread: the file work of the models that cross, one
// job at a time, and the hand back of each result to the game thread.

#pragma once

#include <functional>

namespace coop::printer_model::worker {

// Queues `job` for the thread, which starts at the first call. Any thread.
void Post(std::function<void()> job);

// Runs `step`; a throw is logged and goes no further. A job does inside it what can throw, so its done is queued with
// whatever the step left.
void Guarded(const std::function<void()>& step);

// Queues `done` for the game thread: what a job says when it ends. Any thread.
void PostDone(std::function<void()> done);

// Runs what PostDone queued, in order. Game thread.
void Drain();

// The process is ending: the thread is told to stop and is never joined; waiting jobs are not run.
void Stop();

}  // namespace coop::printer_model::worker
