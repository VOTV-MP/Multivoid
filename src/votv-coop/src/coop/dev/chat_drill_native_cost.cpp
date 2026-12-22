// coop/dev/chat_drill_native_cost.cpp -- the native arm's frame-time legs: spread and cost. See coop/dev/chat_drill_native.h.

#include "chat_drill_native_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/frame_uncap.h"
#include "ue_wrap/engine/umg_build.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace coop::dev::chat_drill_native::detail {
namespace {

namespace CF = coop::chat_feed;
namespace U  = ue_wrap::umg;
using ui::chat_lines::DrillRow;

constexpr unsigned kBaseFrames = 140;     // about as many as a rebuild takes
constexpr int kRebuilds = 5;
constexpr int kShutPairs = 3;           // judged
constexpr int kShutTries = 9;
constexpr unsigned kCostFrames = 600;
constexpr unsigned kWarmFrames = 300;     // after the frame rate limit is lifted
constexpr unsigned kPresentLag = 3;       // frames from the game thread's work to its present, with room
constexpr float kSpreadMs = 4.f;      // over the calm frames' longest
constexpr float kClosedMs = 0.3f;     // p50 over the empty store's
constexpr float kOpen100Ms = 2.f;
constexpr float kOpen200Ms = 4.f;

// The gaps of the frames between two serials, sorted.
bool Gaps(uint64_t from, uint64_t to, std::vector<float>& out) {
    out.clear();
    const bool read = Q([&] { return coop::dev::frame_gaps::Read(from, to, out); });
    std::sort(out.begin(), out.end());
    return (read && !out.empty()) || Invalid("the frame times could not be read");
}

bool Window(unsigned frames, std::vector<float>& out) {
    const uint64_t from = coop::dev::frame_gaps::Serial();
    return Frames(frames) && Gaps(from, from + frames, out);
}

float At(const std::vector<float>& sorted, float share) {
    return sorted[static_cast<size_t>(share * static_cast<float>(sorted.size() - 1))];
}

bool Ascending(const Rows& rows) {
    void* const box = View().history;
    bool ordered = true;
    Q([&] {
        for (size_t i = 0; i < rows.history.size(); ++i)
            ordered = ordered && (i == 0 || rows.history[i - 1].key < rows.history[i].key) &&
                      U::ChildAt(box, static_cast<int32_t>(i)) == rows.history[i].box;
        return true;
    });
    return ordered;
}

void SetSize(float size) {
    Q([size] {
        char text[16];
        std::snprintf(text, sizeof text, "%.2f", static_cast<double>(size));
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_size, text);
        return true;
    });
}

bool NothingLive() {
    return WaitUntil("the live lines to retire", [] {
        std::vector<DrillRow> history, live;
        ui::chat_lines::RowsForDrill(history, live);
        return live.empty();
    });
}

// Whether nothing held the frame rate during the leg; a limit hides a cost under it. `p50`, `p99`: of the calm frames.
bool Unlimited(float p50, float p99) {
    char back[128];
    bool returned = false;
    Q([&] { returned = coop::dev::frame_uncap::Relift("the leg", back, sizeof back); return true; });
    if (returned) return Invalid("the frame rate was limited again during the leg: %s", back);
    if (p50 > 16.f && p50 < 17.3f && p99 < 18.5f)
        return Invalid("the frames still come at 60 a second, which hides what the chat costs");
    return true;
}

// One rebuild of the full history at `size`, and as long a window of calm frames before it.
struct Round {
    float calm = 0.f, longest = 0.f, swap = 0.f;   // the longest frame of each window; `swap`, of the frames the rows were swapped in
    float calmP50 = 0.f, calmP99 = 0.f;
    float first = 0.f;                             // the longest of the frames right after the set, told and not judged
    size_t at = 0, frames = 0;                     // where the longest stands in the rebuild's window
    float p50 = 0.f;
};

bool Rebuild(float size, Round& out) {
    std::vector<float> gaps;
    if (!Frames(30) || !Window(kBaseFrames, gaps)) return false;
    out.calm = gaps.back();
    out.calmP50 = At(gaps, 0.5f);
    out.calmP99 = At(gaps, 0.99f);
    void* old = nullptr;
    Q([&] { old = ui::chat_lines::ReadForDrill(true).history; return true; });
    SetSize(size);
    if (!WaitUntil("the new size to be applied", [old] {
            const auto v = ui::chat_lines::ReadForDrill();
            return v.rebuilding || v.history != old;
        }))
        return false;
    // The first frames after the set may carry its own file write, which is not the rebuild's cost.
    const uint64_t from = coop::dev::frame_gaps::Serial() + kPresentLag;
    if (!WaitUntil("the history to be rebuilt at the new size", [old] {
            std::vector<DrillRow> history, live;
            ui::chat_lines::RowsForDrill(history, live);
            const auto v = ui::chat_lines::ReadForDrill();
            return v.history != old && !v.rebuilding && history.size() == CF::kMaxRetained;
        }))
        return false;
    const uint64_t seen = coop::dev::frame_gaps::Serial();
    const uint64_t to = seen + kPresentLag;   // the frame that swapped the rows in may still be to be presented
    const int most = View().builtPeak;
    // Judged before the frame times: a rebuild done in one tick may have presented no frame to time.
    if (most > 2) return Failed("burst", "%d history rows were built in one tick", most);
    if (to <= from + 4 * kPresentLag) return Invalid("the rebuild took too few frames to be timed");
    if (!Frames(kPresentLag + 1)) return false;
    gaps.clear();
    if (!Q([&] { return coop::dev::frame_gaps::Read(from, to, gaps); })) return Invalid("the frame times could not be read");
    std::vector<float> first;
    if (!Gaps(from - kPresentLag, from, first)) return false;
    out.first = first.back();
    const auto longest = std::max_element(gaps.begin(), gaps.end());
    out.longest = *longest;
    out.at = static_cast<size_t>(longest - gaps.begin()) + 1;
    out.frames = gaps.size();
    out.swap = *std::max_element(gaps.end() - 3 * kPresentLag, gaps.end());
    std::sort(gaps.begin(), gaps.end());
    out.p50 = At(gaps, 0.5f);
    return true;
}

// The longest frame of a rebuild against the longest of as many calm frames, over several rebuilds: a frame the rebuild makes
// long is long in each of them, and one the game makes long by itself is not.
bool Spread(float size) {
    Q([] { CF::Reset(); return true; });
    PushLines("spread", CF::kMaxRetained + CF::kMaxLines);
    if (!WaitHistory(CF::kMaxRetained) || !NothingLive()) return false;
    const float other = size < 1.4f ? size + 0.5f : size - 0.5f;
    std::vector<float> calm, longest;
    float p50 = 0.f, p99 = 0.f;   // of the last calm window: a limit that came back holds to the end of the leg
    for (int i = 0; i < kRebuilds; ++i) {
        Round r;
        if (!Rebuild(i % 2 == 0 ? other : size, r)) return false;
        Note("spread, rebuild %d: the longest frame %.2f ms, the %zu. of %zu, p50 %.2f, at the swap %.2f, right after the set %.2f; the longest of %u calm frames %.2f ms",
             i + 1, static_cast<double>(r.longest), r.at, r.frames, static_cast<double>(r.p50), static_cast<double>(r.swap),
             static_cast<double>(r.first), kBaseFrames, static_cast<double>(r.calm));
        p50 = r.calmP50;
        p99 = r.calmP99;
        calm.push_back(r.calm);
        longest.push_back(r.longest);
        if (!Ascending(ReadRows())) return Failed("order", "the rebuilt history is not in the lines' order");
    }
    std::sort(calm.begin(), calm.end());
    std::sort(longest.begin(), longest.end());
    const float rebuilt = At(longest, 0.5f), still = At(calm, 0.5f);
    Note("spread: the longest frame, the median of %d rebuilds %.2f ms, of the calm windows %.2f ms", kRebuilds, static_cast<double>(rebuilt),
         static_cast<double>(still));
    if (!Unlimited(p50, p99)) return false;
    if (rebuilt >= still + kSpreadMs)
        return Failed("long_frame", "a rebuild's longest frame is %.2f ms, a calm window's %.2f ms", static_cast<double>(rebuilt),
                      static_cast<double>(still));
    return true;
}

// The frame times of a window with the chat as it now stands: the median, which is judged, and the 99th, which is read.
struct Reading {
    float p50 = 0.f, p99 = 0.f;
};

bool Measure(Reading& out) {
    std::vector<float> gaps;
    if (!Frames(60) || !Window(kCostFrames, gaps)) return false;
    out = {At(gaps, 0.5f), At(gaps, 0.99f)};
    return true;
}

bool Fill(int rows) {
    Q([rows] {
        CF::Reset();
        CF::SetRetentionFrozen(rows > CF::kMaxRetained);
        return true;
    });
    PushLines("cost", rows + CF::kMaxLines);
    return WaitHistory(static_cast<size_t>(rows)) && NothingLive();
}

// The empty chat timed, once its last lines are gone.
bool Empty(Reading& out) {
    Q([] { CF::Reset(); return true; });
    return NothingLive() && Measure(out);
}

// A closed chat's cost is less than the game's own frame time moves by in seconds, so it is timed between two empty windows,
// several times, and the median of the differences is judged. A pair whose two empty windows differ by the bound or more is
// not judged: the game itself moved by what is looked for. The open chat's bounds are wide enough for one window each.
bool Cost() {
    Reading empty, open200, open100;
    std::vector<float> empties, shut;
    float p99 = 0.f;
    if (!Empty(empty)) return false;
    for (int i = 0; i < kShutTries && shut.size() < static_cast<size_t>(kShutPairs); ++i) {
        const Reading before = empty;
        Reading closed;
        if (!Fill(CF::kMaxHeldLines) || !Measure(closed)) return false;
        if (ReadRows().history.size() != static_cast<size_t>(CF::kMaxHeldLines))
            return Invalid("the store did not keep its held lines through the closed window");
        if (i == 0 && (!OpenBar() || !Measure(open200) || !CloseBar())) return false;
        if (!Empty(empty)) return false;
        const float cost = closed.p50 - (before.p50 + empty.p50) / 2.f;
        const bool steady = std::fabs(before.p50 - empty.p50) < kClosedMs;
        Note("cost, p50/p99 ms: closed 200 %.2f/%.2f between empty %.2f/%.2f and %.2f/%.2f, so %.2f%s", static_cast<double>(closed.p50),
             static_cast<double>(closed.p99), static_cast<double>(before.p50), static_cast<double>(before.p99),
             static_cast<double>(empty.p50), static_cast<double>(empty.p99), static_cast<double>(cost),
             steady ? "" : " (not judged: the empty windows differ)");
        if (steady) shut.push_back(cost);
        empties.push_back(before.p50);
        p99 = std::max(before.p99, empty.p99);
    }
    empties.push_back(empty.p50);
    if (shut.size() < static_cast<size_t>(kShutPairs))
        return Invalid("the game's own frame time moved too much to time a closed chat");
    if (!Fill(CF::kMaxRetained) || !OpenBar() || !Measure(open100) || !CloseBar()) return false;
    std::sort(shut.begin(), shut.end());
    std::sort(empties.begin(), empties.end());
    const float base = At(empties, 0.5f), closedCost = At(shut, 0.5f);
    const float hundred = open100.p50 - base, held = open200.p50 - base;
    Note("cost, p50/p99 ms: open 100 %.2f/%.2f, open 200 %.2f/%.2f, empty p50 %.2f; closed 200 costs %.2f, the median of %d",
         static_cast<double>(open100.p50), static_cast<double>(open100.p99), static_cast<double>(open200.p50),
         static_cast<double>(open200.p99), static_cast<double>(base), static_cast<double>(closedCost), kShutPairs);
    if (!Unlimited(base, p99)) return false;
    if (closedCost > kClosedMs) return Failed("cost_closed", "200 held lines cost %.2f ms a frame shut", static_cast<double>(closedCost));
    if (hundred >= kOpen100Ms) return Failed("cost_open", "100 lines open cost %.2f ms a frame", static_cast<double>(hundred));
    if (held >= kOpen200Ms) return Failed("cost_open", "200 lines open cost %.2f ms a frame", static_cast<double>(held));
    return true;
}

// `measure` with nothing holding the frame rate, which would hide a cost under it.
bool Uncapped(const std::function<bool()>& measure) {
    const bool lifted = Q([] { return coop::dev::frame_uncap::Uncap(); });
    const bool ok = lifted ? Frames(kWarmFrames) && measure() : Invalid("the frame rate limit could not be lifted");
    Q([] { return coop::dev::frame_uncap::GiveBack(); });
    return ok;
}

}  // namespace

bool LegSpread() {
    float size = 1.f;
    Q([&] { size = coop::config::ResolveFloat(::coop::config_registry::rows::ui_chat_size); return true; });
    const bool ok = Uncapped([size] { return Spread(size); });
    SetSize(size);
    return ok;
}

bool LegCost() {
    const bool ok = Uncapped(&Cost);
    Q([] { CF::SetRetentionFrozen(false); return true; });
    return ok;
}

}  // namespace coop::dev::chat_drill_native::detail
