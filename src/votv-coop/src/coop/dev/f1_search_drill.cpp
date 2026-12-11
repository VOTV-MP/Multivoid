// coop/dev/f1_search_drill.cpp -- see coop/dev/f1_search_drill.h.

#include "coop/dev/f1_search_drill.h"

#include "coop/config/config.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ui/dev_menu.h"
#include "ui/f1_search.h"
#include "ui/imgui_overlay.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::f1_search_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace FS = ui::f1_search;

constexpr const char* kTag = "f1-search";
// A wait on the render thread ends INVALID past this, naming it. It bounds a wait and decides no verdict.
constexpr uint64_t kBoundMs = 60000;
// Frames the offered set must hold still before the queries start.
constexpr int kStableFrames = 30;

enum class Arm { Off, Green, RedMissing };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::f1_search_drill);
        if (s == "green") return Arm::Green;
        if (s == "red_missing") return Arm::RedMissing;
        return Arm::Off;
    }();
    return a;
}

// What a player types, and the control it expects at the top of the answer: the sub it sits in and its anchor. The
// category is read from the result, since the Myself pane is offered under Host tools or Player tools by role.
struct Query {
    const char* text;
    const char* sub;
    const char* anchor;
};
constexpr Query kQueries[] = {
    {"text size", "Text and size", "ui_size"},
    {"snow", "Time and weather", "snow"},
    {"unstuck", "Myself", "unstuck"},
    {"nickname color", "Nameplate", "nickname_color"},
    {"griefer", "Players", "players_online"},
    {"sleep", "Server settings", "world.sleep_speedup"},
};
constexpr size_t kQueryCount = sizeof(kQueries) / sizeof(kQueries[0]);

enum class Step { Start, Type, WaitResults, WaitLanding, Done };

std::atomic<bool> g_milestone{false};   // set by the milestone (any thread); the rest is the render thread's
Step              g_step = Step::Start;
std::vector<ui::dev_menu::PaneRef> g_seen;
int               g_stableFrames = 0;
bool              g_offered[kQueryCount] = {};
size_t            g_idx = 0;
const char*       g_cat = nullptr;      // the category the current query's result is filed under, once found
uint64_t          g_stepMs = 0;
uint64_t          g_startMs = 0;
size_t            g_ran = 0;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void End(RV::Outcome outcome, const std::string& why) {
    RV::Say(kTag, outcome, "%s", why.c_str());
    g_step = Step::Done;
}

bool SameList(const std::vector<ui::dev_menu::PaneRef>& a, const std::vector<ui::dev_menu::PaneRef>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::strcmp(a[i].cat, b[i].cat) != 0 || std::strcmp(a[i].sub, b[i].sub) != 0) return false;
    return true;
}

std::string Where(const Query& q) { return std::string("'") + q.text + "' -> " + q.sub + "|" + q.anchor; }

// The next query this peer is offered, from g_idx on: the others are said and passed over.
bool NextOffered() {
    while (g_idx < kQueryCount && !g_offered[g_idx]) {
        UE_LOGI("%s: SKIP '%s': the %s pane is not offered to this peer", kTag, kQueries[g_idx].text, kQueries[g_idx].sub);
        ++g_idx;
    }
    return g_idx < kQueryCount;
}

void Begin(const std::vector<ui::dev_menu::PaneRef>& offered) {
    size_t count = 0;
    for (size_t i = 0; i < kQueryCount; ++i) {
        for (const auto& r : offered)
            if (std::strcmp(r.sub, kQueries[i].sub) == 0) g_offered[i] = true;
        if (g_offered[i]) ++count;
    }
    if (count == 0) {
        End(RV::Outcome::Invalid, "no query's pane is offered to this peer");
        return;
    }
    UE_LOGI("%s: OFFERED %zu of %zu queries", kTag, count, kQueryCount);
    g_idx = 0;
    NextOffered();
    if (WhichArm() == Arm::RedMissing) {
        const Query& q = kQueries[g_idx];
        if (!FS::DropEntry(q.sub, q.anchor)) {
            End(RV::Outcome::Invalid, "the red arm found no entry " + Where(q) + " to remove");
            return;
        }
        UE_LOGI("%s: arm red_missing removes %s|%s from the index", kTag, q.sub, q.anchor);
    }
    Go(Step::Type);
}

// This query held: the next one, or the end.
void Passed() {
    ++g_ran;
    ++g_idx;
    if (!NextOffered()) {
        End(RV::Outcome::Pass, std::to_string(g_ran) + " queries");
        return;
    }
    Go(Step::Type);
}

void JudgeLanding() {
    const Query& q = kQueries[g_idx];
    const FS::AnchorReport r = FS::Report();
    const bool pane = ui::dev_menu::DrawnSelection(g_cat, q.sub);
    if (r.missed) {
        End(RV::Outcome::Fail, "the pane " + std::string(g_cat) + "|" + q.sub + " was drawn and never called Anchor(" +
                                   q.anchor + ") for " + Where(q));
        return;
    }
    if (pane && r.drawn && r.flashed && r.inView) {
        UE_LOGI("%s: LANDED '%s' pane=1 drawn=1 flashed=1 in_view=1", kTag, q.text);
        Passed();
        return;
    }
    if (r.done) {
        End(RV::Outcome::Fail, "the click on " + Where(q) + " did not land: drawn=" + std::to_string(r.drawn) +
                                   " flashed=" + std::to_string(r.flashed) + " in_view=" + std::to_string(r.inView));
        return;
    }
    if (::GetTickCount64() - g_stepMs > kBoundMs)
        End(RV::Outcome::Invalid, "the pane " + std::string(g_cat) + "|" + q.sub + " never drew");
}

}  // namespace

bool Armed() {
    static const bool on = WhichArm() != Arm::Off;
    return on;
}

void OnMilestone(const char* milestone) {
    if (!Armed() || !milestone) return;
    if (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "joined") != 0 &&
        std::strcmp(milestone, "solo-world") != 0)
        return;
    if (g_milestone.exchange(true, std::memory_order_acq_rel)) return;
    ui::imgui_overlay::SetVisible(true);
    UE_LOGI("%s: %s -- the menu opens and the queries start", kTag, milestone);
}

void Tick() {
    if (!Armed() || g_step == Step::Done || !g_milestone.load(std::memory_order_acquire)) return;
    switch (g_step) {
    case Step::Start: {
        // The role gates are read each frame from state the session publishes after its readiness line: the queries
        // start on the first offered set that stays the same for kStableFrames frames.
        const uint64_t now = ::GetTickCount64();
        if (g_startMs == 0) g_startMs = now;
        std::vector<ui::dev_menu::PaneRef> offered;
        ui::dev_menu::OfferedPanes(offered);
        if (offered.empty() || !SameList(offered, g_seen)) {
            g_seen = offered;
            g_stableFrames = 0;
            if (now - g_startMs > kBoundMs)
                End(RV::Outcome::Invalid, offered.empty() ? "no pane is offered to this peer" : "the offered set never held still");
            return;
        }
        if (++g_stableFrames < kStableFrames) return;
        Begin(offered);
        return;
    }
    case Step::Type: {
        const Query& q = kQueries[g_idx];
        UE_LOGI("%s: QUERY '%s'", kTag, q.text);
        FS::Type(q.text);
        Go(Step::WaitResults);
        return;
    }
    case Step::WaitResults: {
        const Query& q = kQueries[g_idx];
        if (!FS::ResultsFor(q.text)) {
            if (::GetTickCount64() - g_stepMs > kBoundMs) End(RV::Outcome::Invalid, "the search never ran for " + Where(q));
            return;
        }
        // The filter ran for exactly this text: the result is listed or it is not, and nothing later changes that.
        if (!FS::HasResult(q.sub, q.anchor, &g_cat)) {
            End(RV::Outcome::Fail, "the search for " + Where(q) + " does not list the control");
            return;
        }
        UE_LOGI("%s: FOUND '%s' under %s|%s", kTag, q.text, g_cat, q.sub);
        FS::Click(q.sub, q.anchor);
        Go(Step::WaitLanding);
        return;
    }
    case Step::WaitLanding:
        JudgeLanding();
        return;
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::f1_search_drill
