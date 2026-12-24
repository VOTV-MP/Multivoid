// coop/dev/presented_frame.cpp -- see coop/dev/presented_frame.h.

#include "coop/dev/presented_frame.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/perf_probe.h"
#include "coop/dev/tick_probe.h"
#include "coop/dev/worldless_frames.h"
#include "coop/input/game_window_proc.h"
#include "coop/session/rig_ready.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/present_seam.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace coop::dev::presented_frame {
namespace {

namespace present = ue_wrap::present_seam;

// Written at boot by the harness's thread, read by the milestone once boot is over.
constexpr int kMaxReaders = 16;
const char* g_readers[kMaxReaders]{};
int g_readerCount = 0;
std::atomic<bool> g_judged{false};  // one world has been judged

// On the thread that presents, before the engine's own present.
void Before(const present::Present&) {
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
    // Frames presented beside the world's ticks.
    coop::dev::tick_probe::NoteFrame();
}

// The readers that asked have counted nothing: said once, with what each present function came to.
void SayBlind() {
    char names[512];
    size_t at = 0;
    names[0] = '\0';
    for (int i = 0; i < g_readerCount && at < sizeof names; ++i)
        at += static_cast<size_t>(std::snprintf(names + at, sizeof names - at, "%s%s", i ? ", " : "", g_readers[i]));
    char states[320];
    at = 0;
    for (int i = 0; i < present::kSeams && at < sizeof states; ++i) {
        const present::SeamState s = present::StateOf(i);
        at += static_cast<size_t>(std::snprintf(states + at, sizeof states - at, "%s%s resolved=%s armed=%s fired=no",
                                                i ? "; " : "", s.name, s.resolved ? "yes" : "no",
                                                s.armed ? "yes" : "no"));
    }
    UE_LOGE("presented_frame: NO PRESENT SEEN -- the world is up and these frame readers have counted nothing: %s (%s)",
            names, states);
    ue_wrap::log::Flush();
}

// Any thread. Judged at the first gameplay world, unless the window is minimized with nothing presented: a minimized
// window presents nothing, so the silence says nothing yet and the next such world judges.
void OnMilestone(const char* milestone) {
    if (!milestone || (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "world-ready") != 0 &&
                       std::strcmp(milestone, "solo-world") != 0))
        return;
    if (g_judged.load()) return;
    const HWND game = static_cast<HWND>(coop::input::game_window_proc::Hwnd());
    if (!present::AnyFired() && ::IsIconic(game) != FALSE) {  // false for a window not yet found
        UE_LOGI("presented_frame: the window is minimized, so no present is due yet -- not judged at this world");
        return;
    }
    if (g_judged.exchange(true)) return;
    if (!present::AnyFired()) SayBlind();
}

void Hook() {
    present::AddListener({&Before, nullptr});  // before the hooks go in, so no present finds them without it
    coop::rig_ready::milestones.Add(&OnMilestone);
    if (coop::config::ResolveFlag(::coop::config_registry::rows::presented_frame_red)) {
        UE_LOGW("presented_frame: [dev] presented_frame_red=1 -- the present is left unhooked (red)");
        return;
    }
    if (!ue_wrap::hook::Init()) {
        UE_LOGE("presented_frame: hook::Init failed -- the present is not hooked");
        return;
    }
    present::Install();
}

}  // namespace

void Need(const char* reader) {
    if (g_readerCount >= kMaxReaders) {
        UE_LOGE("presented_frame: %s is not listed -- the table holds %d readers", reader, kMaxReaders);
        return;
    }
    g_readers[g_readerCount++] = reader;
    if (g_readerCount == 1) Hook();
    UE_LOGI("presented_frame: %s asked for presented frames -- the present is %s", reader,
            Hooked() ? "hooked" : "NOT hooked");
}

bool Hooked() {
    for (int i = 0; i < present::kSeams; ++i)
        if (present::StateOf(i).armed) return true;
    return false;
}

}  // namespace coop::dev::presented_frame
