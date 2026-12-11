// coop/dev/f1_tour_drill.cpp -- see coop/dev/f1_tour_drill.h.

#include "coop/dev/f1_tour_drill.h"

#include "coop/config/config.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ui/dev_menu.h"
#include "ui/imgui_overlay.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::f1_tour_drill {
namespace {

namespace RV = coop::rig_verdict;

constexpr const char* kTag = "f1-tour";
// A wait on the render thread or on the rig ends INVALID past this, naming it. It bounds a wait and decides no verdict.
constexpr uint64_t kBoundMs = 60000;
// The trigger file is looked for this often, as the rejoin trigger of coop/dev/rehost_rejoin.cpp is.
constexpr uint64_t kPollMs = 1000;
// ImGui sizes a child from the previous frame's content: the probe is read on the second frame a pane is drawn.
constexpr int kDrawnFrames = 2;
// Frames the offered set must hold still before the tour starts.
constexpr int kStableFrames = 30;

enum class Arm { Off, On, RedSkip };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::f1_tour_drill);
        if (s == "on") return Arm::On;
        if (s == "red_skip") return Arm::RedSkip;
        return Arm::Off;
    }();
    return a;
}

enum class Step { Start, Ask, WaitDraw, WaitTrigger, Done };

struct Pane {
    std::string cat, sub;
    bool walked = false;
};

// Set by the milestone (any thread); everything below it is the render thread's.
std::atomic<bool> g_milestone{false};
Step              g_step = Step::Start;
std::vector<ui::dev_menu::PaneRef> g_seen;   // the offered set of the last frame, while the start waits for it to settle
int               g_stableFrames = 0;
std::vector<Pane> g_panes;       // the offered panes at the start, in Tree() order
size_t            g_idx = 0;     // the pane being asked for or shot
size_t            g_skip = SIZE_MAX;   // red_skip: the one pane left out
uint64_t          g_stepMs = 0;  // when the current step began
uint64_t          g_nextPollMs = 0;
int               g_drawnFrames = 0;
float             g_hscrollPx = 0.f;
float             g_framePx = 0.f;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void End(RV::Outcome outcome, const std::string& why) {
    RV::Say(kTag, outcome, "%s", why.c_str());
    g_step = Step::Done;
}

std::string Name(const std::string& cat, const std::string& sub) { return cat + "|" + sub; }

const std::wstring& TriggerPath() {
    static const std::wstring path = ue_wrap::paths::ExeDir() + L"\\multivoid-f1tour.next";
    return path;
}

bool Held(const std::vector<ui::dev_menu::PaneRef>& list, const Pane& p) {
    for (const auto& r : list)
        if (p.cat == r.cat && p.sub == r.sub) return true;
    return false;
}

bool SameList(const std::vector<ui::dev_menu::PaneRef>& a, const std::vector<ui::dev_menu::PaneRef>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::strcmp(a[i].cat, b[i].cat) != 0 || std::strcmp(a[i].sub, b[i].sub) != 0) return false;
    return true;
}

bool Started(const char* cat, const char* sub) {
    for (const Pane& p : g_panes)
        if (p.cat == cat && p.sub == sub) return true;
    return false;
}

// The end of the tour: the offered set must be the one it started with, and every pane of it walked.
void Judge() {
    std::vector<ui::dev_menu::PaneRef> now;
    ui::dev_menu::OfferedPanes(now);
    for (const Pane& p : g_panes) {
        if (!Held(now, p)) {
            End(RV::Outcome::Invalid, "the offered set changed during the tour: " + Name(p.cat, p.sub) +
                                          " was offered at the start and is not now");
            return;
        }
    }
    for (const auto& r : now) {
        if (!Started(r.cat, r.sub)) {
            End(RV::Outcome::Invalid, "the offered set changed during the tour: " + Name(r.cat, r.sub) +
                                          " is offered now and was not at the start");
            return;
        }
    }
    for (const Pane& p : g_panes) {
        if (!p.walked) {
            End(RV::Outcome::Fail, Name(p.cat, p.sub) + " offered but not toured");
            return;
        }
    }
    End(RV::Outcome::Pass, std::to_string(g_panes.size()) + " pages");
}

}  // namespace

bool Armed() {
    static const bool on = WhichArm() != Arm::Off;
    return on;
}

void OnMilestone(const char* milestone) {
    if (!Armed() || !milestone) return;
    if (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "joined") != 0) return;
    if (g_milestone.exchange(true, std::memory_order_acq_rel)) return;
    ui::imgui_overlay::SetVisible(true);
    UE_LOGI("%s: %s -- the menu opens and the tour starts", kTag, milestone);
}

void NotePaneDrawn(float hscrollPx, float framePx) {
    if (g_step != Step::WaitDraw) return;
    g_hscrollPx = hscrollPx;
    g_framePx = framePx;
    ++g_drawnFrames;
}

void Tick() {
    if (!Armed() || g_step == Step::Done || !g_milestone.load(std::memory_order_acquire)) return;
    const uint64_t now = ::GetTickCount64();
    switch (g_step) {
    case Step::Start: {
        // The role gates are read each frame from state the session publishes after its readiness line, so the tour
        // starts on the first set that stays the same for kStableFrames frames, and a set that changes later is
        // the INVALID of Judge.
        if (g_stepMs == 0) g_stepMs = now;
        std::vector<ui::dev_menu::PaneRef> offered;
        ui::dev_menu::OfferedPanes(offered);
        if (offered.empty() || !SameList(offered, g_seen)) {
            g_seen = offered;
            g_stableFrames = 0;
        } else if (++g_stableFrames < kStableFrames) {
            return;
        } else {
            for (const auto& r : offered) g_panes.push_back({r.cat, r.sub, false});
        }
        if (g_panes.empty()) {
            if (now - g_stepMs > kBoundMs)
                End(RV::Outcome::Invalid, offered.empty() ? "no pane is offered to this peer"
                                                           : "the offered set never held still");
            return;
        }
        if (WhichArm() == Arm::RedSkip) g_skip = g_panes.size() - 1;
        UE_LOGI("%s: OFFERED %zu pane(s)", kTag, g_panes.size());
        Go(Step::Ask);
        return;
    }
    case Step::Ask: {
        if (g_idx == g_skip) {
            UE_LOGI("%s: arm red_skip leaves %s|%s untoured", kTag, g_panes[g_idx].cat.c_str(),
                    g_panes[g_idx].sub.c_str());
            ++g_idx;
        }
        if (g_idx >= g_panes.size()) {
            Judge();
            return;
        }
        ui::dev_menu::RequestSelect(g_panes[g_idx].cat.c_str(), g_panes[g_idx].sub.c_str());
        g_drawnFrames = 0;
        Go(Step::WaitDraw);
        return;
    }
    case Step::WaitDraw: {
        Pane& p = g_panes[g_idx];
        if (ui::dev_menu::DrawnSelection(p.cat.c_str(), p.sub.c_str()) && g_drawnFrames >= kDrawnFrames) {
            UE_LOGI("f1-probe %s|%s hscroll_px=%.0f frame_px=%.0f", p.cat.c_str(), p.sub.c_str(), g_hscrollPx,
                    g_framePx);
            UE_LOGI("%s: PAGE %s|%s", kTag, p.cat.c_str(), p.sub.c_str());
            p.walked = true;
            g_nextPollMs = 0;
            Go(Step::WaitTrigger);
            return;
        }
        if (now - g_stepMs > kBoundMs) {
            End(RV::Outcome::Invalid, "the pane " + Name(p.cat, p.sub) + " never drew");
        }
        return;
    }
    case Step::WaitTrigger: {
        if (now - g_stepMs > kBoundMs) {
            const Pane& p = g_panes[g_idx];
            End(RV::Outcome::Invalid, "no trigger from the rig within a minute of the page " + Name(p.cat, p.sub));
            return;
        }
        if (now < g_nextPollMs) return;
        g_nextPollMs = now + kPollMs;
        if (::GetFileAttributesW(TriggerPath().c_str()) == INVALID_FILE_ATTRIBUTES) return;
        // A file that cannot be deleted yet (the rig still has it open) is not consumed: the next poll takes it, so one
        // trigger never serves two pages.
        if (!::DeleteFileW(TriggerPath().c_str())) return;
        ++g_idx;
        Go(Step::Ask);
        return;
    }
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::f1_tour_drill
