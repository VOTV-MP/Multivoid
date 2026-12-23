// coop/interactables/laptop_power.cpp -- see coop/interactables/laptop_power.h.

#include "coop/interactables/laptop_power.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

namespace coop::laptop_power {
namespace {

namespace L  = ue_wrap::laptop;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowUbergraph, "laptop_power", L"laptop_C", L"ExecuteUbergraph_laptop", Declared);
constexpr int kTagUbergraph = 0x4C505730;  // 'LPW0'

bool     g_tried = false;
Counts   g_counts;
Observer g_observer = nullptr;

// The tracker belongs to one computer and is reset only when another is met: a chain in flight stays in flight
// whatever the session does.
ue_wrap::CachedObjRef g_computer;
Tracker               g_tracker;

// A followed call between its PRE and its POST, by the gate's depth: the nested press rewrites the frame's
// EntryPoint inside a call that is still running, so the entry is read at PRE and carried.
struct Before {
    int32_t       entry = -1;  // -1: not a followed call
    L::PowerState power;
};
constexpr int kMaxDepth = 32;
Before          g_before[kMaxDepth];
sg::EntryReader g_entry;

bool Followable(int32_t entry) {
    return entry == kEntryPress || entry == kEntryFirstResume || entry == kEntrySecondResume ||
           entry == kEntryPowerChanged || entry == kEntryAutoPress || entry == kEntryHit;
}

// Hot: the graph runs every frame while a disc slides. An entry the lane does not follow costs the entry compare.
sg::Verdict OnPre(const sg::Call& c) {
    ++g_counts.calls;
    if (c.depth <= 0 || c.depth >= kMaxDepth) return sg::Verdict::Run;
    Before& b = g_before[c.depth];
    const int32_t entry = g_entry.Of(c);
    b.entry = Followable(entry) && L::ReadPowerOf(c.object, b.power) ? entry : -1;
    return sg::Verdict::Run;
}

void OnPost(const sg::Call& c) {
    if (c.depth <= 0 || c.depth >= kMaxDepth) return;
    Before& b = g_before[c.depth];
    if (b.entry < 0) return;
    const int32_t entry = b.entry;
    b.entry = -1;
    L::PowerState after;
    if (!L::ReadPowerOf(c.object, after)) return;
    if (!g_computer.Is(c.object)) {
        g_tracker = {};
        g_computer.Set(c.object);
    }
    switch (entry) {
    case kEntryPress: {
        ++g_counts.press;
        const bool was = g_tracker.p15;
        g_tracker.Press(b.power.anim, after.anim);
        if (!was && g_tracker.p15) ++g_counts.armed;
        break;
    }
    case kEntryFirstResume:
        ++g_counts.firstResume;
        g_tracker.FirstResume(after.powered);
        break;
    case kEntrySecondResume:
        ++g_counts.secondResume;
        g_tracker.SecondResume();
        break;
    case kEntryPowerChanged: ++g_counts.powerChanged; break;  // a chain cut by a blackout still resumes
    case kEntryAutoPress:    ++g_counts.autoPress; break;
    case kEntryHit:
        ++g_counts.hit;
        g_tracker.Hit(b.power.anim);  // read at the PRE: the hit runs nested in the game's damage entry
        break;
    }
    if (!g_observer) return;
    Followed f;
    f.entry = entry;
    f.frameEntryAtPost = g_entry.Of(c);
    f.depth = c.depth;
    f.before = b.power;
    f.after = after;
    f.tracker = g_tracker;
    f.level = LevelOf(g_tracker, after.powered, after.isOpened);
    g_observer(f);
}

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("laptop_power selftest FAIL: %s", what);
    };
    auto is = [](const Tracker& t, bool powered, bool opened, int chain, int target) {
        const Level l = LevelOf(t, powered, opened);
        return l.chain == chain && l.target == target;
    };
    {
        Tracker t;
        check(is(t, true, false, 0, 0) && is(t, true, true, 0, 1), "a settled computer's level is isOpened");
        t.Press(false, true);
        check(t.p15 && !t.p315 && is(t, true, false, 1, 1) && is(t, true, true, 1, 0),
              "an accepted press arms the first delay and aims away from isOpened");
        t.FirstResume(true);
        check(!t.p15 && t.p315 && is(t, true, false, 1, 1), "the first resume hands the chain to the second delay");
        t.SecondResume();
        check(!t.InFlight() && is(t, true, true, 0, 1), "the second resume settles the chain");
    }
    {
        Tracker t;
        t.Press(false, false);
        check(!t.InFlight(), "a refused press on an idle computer arms nothing");
        t.Press(false, true);
        t.Press(true, true);
        check(t.p15 && !t.p315, "a refused press in the first delay arms nothing more");
        t.FirstResume(true);
        t.Press(true, true);
        check(!t.p15 && t.p315, "a refused press in the second delay arms nothing");
    }
    {
        Tracker t;
        t.Press(false, true);
        check(is(t, false, false, 1, 0), "a blackout in the first delay leaves it in flight, aimed at off");
        t.FirstResume(false);
        check(!t.InFlight() && is(t, false, false, 0, 0), "a first resume without power ends the chain");
        t.Press(false, true);
        t.FirstResume(true);
        check(t.p315 && is(t, true, false, 1, 1), "a first delay that outlived a blackout goes on with the power back");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        check(is(t, false, false, 1, 0), "a blackout in the second delay leaves it in flight, aimed at off");
        t.SecondResume();
        check(!t.InFlight() && is(t, false, false, 0, 0), "the zombie's resume settles it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Press(false, true);
        check(t.p15 && t.p315 && is(t, true, false, 1, kTargetUnknown),
              "a press on a zombie is two nodes and an unknown target");
        t.SecondResume();
        check(t.p15 && !t.p315 && is(t, true, true, 1, 0), "the zombie's resume leaves the press's node");
        t.FirstResume(true);
        t.SecondResume();
        check(!t.InFlight(), "both of its resumes settle it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.Press(false, true);
        t.FirstResume(true);
        check(!t.p15 && t.p315, "a press on a pending first delay is the same node: one resume ends it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.Hit(true);
        check(t.p15 && !t.p315 && is(t, true, false, 1, 1), "a hit in the first delay changes nothing");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Hit(true);
        check(t.p15 && t.p315 && is(t, true, false, 1, kTargetUnknown),
              "a hit in the second delay arms the first one again");
        t.FirstResume(true);
        check(!t.p15 && t.p315 && is(t, true, false, 1, 1), "the hit's resume leaves the second delay pending");
        t.SecondResume();
        check(!t.InFlight(), "one second resume then settles the chain");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Hit(true);
        t.SecondResume();
        check(t.p15 && !t.p315 && is(t, true, true, 1, 0), "a second resume ahead of the hit's leaves the hit's node");
        t.FirstResume(true);
        t.SecondResume();
        check(!t.InFlight(), "its two resumes settle it");
    }
    if (pass == total) {
        UE_LOGI("laptop_power selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("laptop_power selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

Level LevelOf(const Tracker& tracker, bool powered, bool isOpened) {
    Level l;
    l.chain = tracker.InFlight() ? 1 : 0;
    if (tracker.p15 && tracker.p315) l.target = kTargetUnknown;
    else if (tracker.InFlight() && powered) l.target = isOpened ? 0 : 1;
    else l.target = isOpened ? 1 : 0;
    return l;
}

View Read() {
    View v;
    v.watching = g_tried && sg::NameWatchLive(kRowUbergraph, kTagUbergraph);
    void* const computer = L::Instance();
    v.computer = L::ReadPowerOf(computer, v.power);
    if (g_computer.Is(computer)) v.tracker = g_tracker;
    v.level = LevelOf(v.tracker, v.power.powered, v.power.isOpened);
    v.counts = g_counts;
    return v;
}

// The install pump calls this every tick; past the first call it is one compare.
void Install() {
    if (g_tried) return;
    g_tried = true;
    const bool placed = L::EnsureResolved() && L::Instance() != nullptr;
    if (sg::WatchName(kRowUbergraph, kTagUbergraph, &OnPre, &OnPost) &&
        sg::NameWatchLive(kRowUbergraph, kTagUbergraph)) {
        UE_LOGI("[LAPTOP-POWER] the watch on the computer's power chain is registered (its computer already placed: "
                "%d)", placed ? 1 : 0);
        return;
    }
    UE_LOGE("[LAPTOP-POWER] the script-body gate refused the watch on the computer's graph -- its power chain is not "
            "followed for the rest of this process");
}

// Its caller is the install pump too: run once and kept.
bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

void DevSetObserver(Observer observer) { g_observer = observer; }

}  // namespace coop::laptop_power
