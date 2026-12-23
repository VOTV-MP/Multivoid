// coop/dev/presented_frame.cpp -- see coop/dev/presented_frame.h.

#include "coop/dev/presented_frame.h"

#include "coop/dev/frame_gaps.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/perf_probe.h"
#include "coop/dev/worldless_frames.h"
#include "ue_wrap/engine/present_seam.h"

namespace coop::dev::presented_frame {
namespace {

// On the thread that presents, before the engine's own present.
void Before(const ue_wrap::present_seam::Present&) {
    // The frame count, the anchor for ms/frame. fps=0 while everything else ticks says nothing is presented: a
    // minimized window, or a present seam unlinked.
    coop::dev::perf_probe::NoteFrame();
    // The frame clock a drill arms: the gap to the previous present.
    coop::dev::frame_gaps::NoteFrame();
    // The input probe samples with no surface open too, the state in which the game owns text.
    coop::dev::input_focus_probe::NoteFrame();
    // Frames presented per WorldKind: the one place "does the game present frames when no world exists" can
    // be asked.
    coop::dev::worldless_frames::NoteFrame();
}

}  // namespace

void Install() { ue_wrap::present_seam::AddListener({&Before, nullptr}); }

}  // namespace coop::dev::presented_frame
