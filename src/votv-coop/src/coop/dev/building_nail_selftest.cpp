// coop/dev/building_nail_selftest.cpp -- see coop/dev/building_nail_selftest.h.

#include "coop/dev/building_nail_selftest.h"

#include "coop/building/building_nail.h"
#include "coop/building/building_state.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/net/protocol.h"  // ReliableKind
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace coop::dev::building_nail_selftest {
namespace {

namespace BN = coop::building_nail;
namespace BS = coop::building_state;
namespace BW = coop::element::bind_wait;

// Synthetic ids: above kMaxElements (65536) and below kInvalidId, away from bind_wait_selftest's 0xFFFE0000 block.
constexpr uint32_t kEnd = 0xFFFD0000u;   // end ids kEnd .. kEnd+15
constexpr uint32_t kNail = 0xFFFD1000u;  // nail ids kNail .. kNail+15
constexpr uint16_t kKind = static_cast<uint16_t>(coop::net::ReliableKind::BuildingState);  // the kind the link holds under

std::vector<uint32_t> g_boundEnds;  // the ends the stand-in registry says are bound
std::vector<uint32_t> g_links;      // the nails the link ran on, in order
uint32_t g_goneNail = 0;            // the nail whose copy the stand-in says is gone

bool TestEndBound(uint32_t end) {
    for (uint32_t b : g_boundEnds)
        if (b == end) return true;
    return false;
}
bool TestCopyLive(uint32_t nail) { return nail != g_goneNail; }
bool TestLink(uint32_t nail) {
    g_links.push_back(nail);
    return true;
}

BS::NailSuffix Ends(uint32_t a, uint32_t b) {
    BS::NailSuffix s;
    s.eidA = a;
    s.eidB = b;
    return s;
}

bool Links(std::initializer_list<uint32_t> nails) {
    if (g_links.size() != nails.size()) return false;
    size_t i = 0;
    for (uint32_t n : nails)
        if (g_links[i++] != n) return false;
    return true;
}

// A bind of `end` and the pump that replays the hold it released, as the reliable drain does.
void Bound(uint32_t end) {
    BW::OnBound(end);
    BW::Pump();
}

int64_t Balance() {
    return static_cast<int64_t>(BW::HeldOf(kKind)) - BW::ReplayedOf(kKind) - BW::DroppedOf(kKind) - BW::GivenUpOf(kKind);
}

// The first check that fails, named; null when every one holds.
const char* Checks(int& total) {
    const int64_t balance0 = Balance();
    auto check = [&](bool ok, const char* what) -> const char* {
        ++total;
        return ok ? nullptr : what;
    };
    const char* bad = nullptr;
    auto expect = [&](bool ok, const char* what) {
        const char* r = check(ok, what);
        if (!bad) bad = r;
    };

    // 1. A copy that waits on two ends: both marked, both held, not linked.
    BN::OnApplied(kNail + 1, nullptr, Ends(kEnd + 1, kEnd + 2), /*broken=*/false, /*built=*/true);
    expect(BW::IsDeferred(kEnd + 1) && BW::IsDeferred(kEnd + 2), "a copy's two unbound ends were not marked deferred");
    expect(BW::Holds(kEnd + 1, kKind) && BW::Holds(kEnd + 2, kKind), "a copy's two unbound ends were not held");
    expect(g_links.empty() && !BN::IsLinked(kNail + 1), "a copy linked before its ends had bound");

    // 2. It links when the second end binds, and not at the first.
    Bound(kEnd + 1);
    expect(g_links.empty(), "a copy linked when only one of its two ends had bound");
    Bound(kEnd + 2);
    expect(Links({kNail + 1}), "a copy did not link, once, when its second end bound");
    expect(!BW::IsDeferred(kEnd + 1) && !BW::IsDeferred(kEnd + 2) && !BW::Holds(kEnd + 1, kKind),
           "a linked copy left a mark or a hold behind");

    // 3. A give-up of one end leaves the copy unlinked where it stands, whatever binds after.
    g_links.clear();
    BN::OnApplied(kNail + 2, nullptr, Ends(kEnd + 3, kEnd + 4), /*broken=*/false, true);
    BW::GiveUp(kEnd + 3, "selftest: the end was destroyed before its bind");
    Bound(kEnd + 4);
    expect(g_links.empty() && !BN::IsLinked(kNail + 2), "a copy linked after one of its ends was given up");
    BN::OnCopyEnd(kNail + 2);

    // 4. A copy's hold goes with the copy, and so does the mark this module took.
    BN::OnApplied(kNail + 3, nullptr, Ends(kEnd + 5, kEnd + 6), /*broken=*/false, true);
    BN::OnCopyEnd(kNail + 3);
    expect(!BW::Holds(kEnd + 5, kKind) && !BW::Holds(kEnd + 6, kKind), "a copy that ended kept a hold");
    expect(!BW::IsDeferred(kEnd + 5) && !BW::IsDeferred(kEnd + 6), "a copy that ended kept a mark");

    // 5. Ends that are no element, or already bound, link at once and take no hold.
    g_links.clear();
    g_boundEnds = {kEnd + 7, kEnd + 8};
    const uint32_t before = BN::HoldsTaken();
    BN::OnApplied(kNail + 4, nullptr, Ends(0, 0), /*broken=*/false, true);
    BN::OnApplied(kNail + 5, nullptr, Ends(kEnd + 7, kEnd + 8), /*broken=*/false, true);
    expect(Links({kNail + 4, kNail + 5}), "a copy with no waiting end did not link at once");
    expect(BN::HoldsTaken() == before, "a copy with no waiting end took a hold");
    g_boundEnds.clear();

    // 6. Copies that wait on one end share one hold, and one replay links them both.
    g_links.clear();
    const uint32_t beforeShared = BN::HoldsTaken();
    BN::OnApplied(kNail + 6, nullptr, Ends(kEnd + 9, 0), /*broken=*/false, true);
    BN::OnApplied(kNail + 7, nullptr, Ends(kEnd + 9, 0), /*broken=*/false, true);
    expect(BN::HoldsTaken() == beforeShared + 1, "two copies waiting on one end took more than one hold");
    Bound(kEnd + 9);
    expect(Links({kNail + 6, kNail + 7}), "one end's replay did not link every copy waiting on it");

    // 7. A state that changes a waiting copy's ends replaces what it waits on: the old end's hold goes.
    g_links.clear();
    BN::OnApplied(kNail + 8, nullptr, Ends(kEnd + 10, kEnd + 11), /*broken=*/false, true);
    BN::OnApplied(kNail + 8, nullptr, Ends(kEnd + 10, 0), /*broken=*/false, false);
    expect(!BW::Holds(kEnd + 11, kKind) && !BW::IsDeferred(kEnd + 11), "a state that dropped an end left its hold behind");
    Bound(kEnd + 10);
    expect(Links({kNail + 8}), "a copy whose state replaced its ends did not link when the remaining end bound");

    // 8. A copy that is gone when its ends bind is not linked.
    g_links.clear();
    g_goneNail = kNail + 9;
    BN::OnApplied(kNail + 9, nullptr, Ends(kEnd + 12, 0), /*broken=*/false, true);
    Bound(kEnd + 12);
    expect(g_links.empty(), "a link ran on a copy that was gone");
    g_goneNail = 0;

    for (uint32_t i = 1; i <= 9; ++i) BN::OnCopyEnd(kNail + i);
    for (uint32_t i = 0; i < 16; ++i) BW::GiveUp(kEnd + i, "selftest cleanup");
    expect(Balance() == balance0, "the tallies of the building state kind do not balance after the checks");
    return bad;
}

void Run() {
    if (coop::config::ResolveInt(::coop::config_registry::rows::bind_wait_red) != 0) {
        UE_LOGI("[BUILDING-NAIL-SELFTEST] SKIPPED: bind_wait_red=1 refuses every hold");
        return;
    }
    if (BW::HasHolds()) {
        UE_LOGW("[BUILDING-NAIL-SELFTEST] SKIPPED: real holds present");
        return;
    }
    // No trace: the holds and tallies the checks make are put back, so a drill's `held=` and the join proof read real holds.
    const BW::Counters saved = BW::SaveCounters(kKind);
    const BN::selftest::Hooks hooks = {&TestEndBound, &TestCopyLive, &TestLink};
    BN::selftest::SetHooks(&hooks);
    int total = 0;
    const char* failed = Checks(total);
    BN::selftest::SetHooks(nullptr);
    BW::RestoreCounters(kKind, saved);
    if (failed) UE_LOGE("[BUILDING-NAIL-SELFTEST] FAIL: %s", failed);
    else UE_LOGI("[BUILDING-NAIL-SELFTEST] PASS (%d checks)", total);
}

}  // namespace

bool RunOnce() {
    static std::atomic<bool> posted{false};
    if (posted.exchange(true)) return true;
    ue_wrap::game_thread::Post([] { Run(); });
    return true;
}

}  // namespace coop::dev::building_nail_selftest
