// coop/dev/join_minimized_drill.cpp -- see coop/dev/join_minimized_drill.h. It reads the join's cover
// (ui/join_cover), whose fade runs on the clock whether or not a frame is presented.

#include "coop/dev/join_minimized_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/presented_frame.h"
#include "coop/input/game_window_proc.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"
#include "harness/autotest.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/present_seam.h"
#include "ui/native_surface.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::dev::join_minimized_drill {
namespace {

constexpr const char* kTag = "join-minimized";

// The cover's fade is 0.4 s of the clock; this many ticks with the cover still held means the fade is not running, which
// the drill cannot judge.
constexpr int kLiftTickBound = 600;

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::join_minimized_drill);
    return s;
}

enum class Stage { Minimize, Join, Lift, Done };

// Game thread, except g_joined (set by the milestone, which any thread may say) and g_asked (the boot thread's).
Stage g_stage = Stage::Minimize;
HWND g_minimized = nullptr;  // the window last minimized: a recreated window is minimized again
std::atomic<HWND> g_asked{nullptr};  // the window the boot asked to minimize, before any tick
int g_reasserts = 0;         // times the same window was found restored during the join and minimized again
int g_liftTicks = 0;         // ticks since the join completed with the cover still held
std::atomic<bool> g_joined{false};

void Finish(coop::rig_verdict::Outcome outcome, const char* why) {
    coop::rig_verdict::Say(kTag, outcome, "%s", why);
    g_stage = Stage::Done;
}

}  // namespace

void OnBoot() {
    if (!IsEnabled() || !harness::autotest::IsClientRole()) return;
    // Before the minimize: the drill judges by whether a present came, so the hook goes in first.
    coop::dev::presented_frame::Need("join_minimized_drill");
    HWND const hwnd = static_cast<HWND>(coop::input::game_window_proc::Hwnd());
    if (!hwnd) {
        UE_LOGW("join-minimized: no game window at boot; the first tick looks for it");
        return;
    }
    // Asked, not sent: the window's own thread is loading and takes it with its next messages, which the engine pumps
    // ahead of the frame it draws.
    ::ShowWindowAsync(hwnd, SW_MINIMIZE);
    g_asked.store(hwnd, std::memory_order_release);
    UE_LOGI("join-minimized: asked HWND=%p to minimize at boot", hwnd);
}

void OnMilestone(const char* milestone) {
    if (!IsEnabled() || !milestone || std::strcmp(milestone, "joined") != 0) return;
    g_joined.store(true, std::memory_order_release);
}

void OnFrameTail() {
    if (!IsEnabled() || g_stage == Stage::Done) return;
    namespace V = coop::rig_verdict;
    if (!harness::autotest::IsClientRole()) {
        UE_LOGW("join-minimized: a client-only drill, set on the host: doing nothing");
        g_stage = Stage::Done;
        return;
    }
    const bool presented = ue_wrap::present_seam::AnyFired();
    HWND hwnd = coop::dev::game_window::GameWindow();

    switch (g_stage) {
    case Stage::Minimize:
        if (!coop::dev::presented_frame::Hooked()) {
            Finish(V::Outcome::Invalid, "the engine's present is not hooked, so a presented frame could not be seen");
            return;
        }
        if (g_joined.load(std::memory_order_acquire)) {
            Finish(V::Outcome::Invalid, "the join completed before the window was minimized");
            return;
        }
        if (!hwnd) return;  // the window is not there yet: the next tick looks again
        if (presented) {
            Finish(V::Outcome::Invalid, "the window presented a frame before the drill could minimize it");
            return;
        }
        ::ShowWindow(hwnd, SW_MINIMIZE);
        g_minimized = hwnd;
        UE_LOGI("join-minimized: minimized HWND=%p, no frame presented yet (asked at boot: %s)", hwnd,
                g_asked.load(std::memory_order_acquire) == hwnd ? "yes" : "no");
        g_stage = Stage::Join;
        return;

    case Stage::Join: {
        if (presented) {
            Finish(V::Outcome::Invalid,
                   "the window presented a frame before the join completed, so the minimize did not take");
            return;
        }
        if (!g_joined.load(std::memory_order_acquire)) {
            // Hold it minimized: a window the engine recreated, or restored, is minimized again.
            if (hwnd && (hwnd != g_minimized || !::IsIconic(hwnd))) {
                if (hwnd == g_minimized) ++g_reasserts;
                else UE_LOGI("join-minimized: the window was recreated, minimizing HWND=%p", hwnd);
                ::ShowWindow(hwnd, SW_MINIMIZE);
                g_minimized = hwnd;
            }
            return;
        }
        // The first game-thread tick after join_progress::Complete: the SnapshotComplete case has run to its
        // end, or faulted and skipped the rest, and left the window up.
        if (coop::world_load_episode::InReconcileWindow()) {
            Finish(V::Outcome::Fail,
                   "the join completed on a window that never presented a frame, but the reconcile window is "
                   "still up: the snapshot-complete case did not finish");
            return;
        }
        const char* why = coop::world_load_episode::LastReconcileLowerReason();
        if (std::strcmp(why, "SnapshotComplete") != 0) {
            char said[160];
            std::snprintf(said, sizeof(said), "the reconcile window was lowered by '%s', not by the snapshot's "
                          "completion, so the case's end is not measured", why);
            Finish(V::Outcome::Invalid, said);
            return;
        }
        if (!ui::native_surface::CoverStands()) {
            Finish(V::Outcome::Invalid, "no join cover stood when the join completed");
            return;
        }
        UE_LOGI("join-minimized: the reconcile window lowered with the snapshot and no frame was presented "
                "(re-minimized %d x); the cover lifts on the clock", g_reasserts);
        g_stage = Stage::Lift;
        return;
    }

    case Stage::Lift:
        // The cover dropping is the event; its fade runs on the clock, with or without a presented frame.
        if (!ui::native_surface::CoverStands()) {
            UE_LOGI("join-minimized: the cover's fade is complete; restoring HWND=%p", hwnd);
            if (hwnd) ::ShowWindow(hwnd, SW_RESTORE);
            V::Say(kTag, V::Outcome::Pass,
                   "the join completed on a window that never presented a frame, and the cover lifted");
            UE_LOGI("join-minimized: DONE on client");
            g_stage = Stage::Done;
            return;
        }
        if (++g_liftTicks > kLiftTickBound)
            Finish(V::Outcome::Invalid, "the join cover's fade did not finish within the tick bound");
        return;

    case Stage::Done:
        return;
    }
}

}  // namespace coop::dev::join_minimized_drill
