// coop/dev/window_probe_detail.h -- what window_probe.cpp and window_probe_order.cpp share.
#pragma once

#include <string>

namespace coop::dev::window_probe::detail {

constexpr const char* kTag = "window_probe";

// True while the probe's own scratch draws run, so the draw hook never counts one.
extern bool g_inMeasure;

// MEASURE 2: two overlapping dabs, A then B and B then A, on scratch render targets of the window's size and format that
// start as a copy of its rt_w (as it is, and under a grime layer), the pixels hashed both ways. Says its own detail lines.
// `result` is the text after `MEASURE 2`. Game thread, the host's.
void MeasureDabOrder(void* window, std::string& result);

}  // namespace coop::dev::window_probe::detail
