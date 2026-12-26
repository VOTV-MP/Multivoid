// coop/dev/end_drill_burst.cpp -- see coop/dev/end_drill.h: many props ended in one tick. The burst and what is read of
// it, and the host's two legs on eighty: announced ends must not read as a purge, neither between two scans of dead
// elements nor in the tick a scan is due.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/end_red.h"
#include "coop/element/mirror_managers.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/registry_reaper.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <chrono>
#include <unordered_map>
#include <vector>

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace ER = coop::dev::end_red;
namespace PT = coop::prop_element_tracker;
namespace R  = ue_wrap::reflection;
namespace RD = coop::registry_reaper::dev;

using Clock = std::chrono::steady_clock;

constexpr int   kMaxAgain = 3;      // controls made again because the re-seed re-snapshotted
constexpr float kSpacing = 30.f;    // between two props of a burst

struct Member {
    ue_wrap::CachedObjRef ref;
    void*    raw = nullptr;
    int32_t  idx = -1;
    uint32_t eid = 0;
    bool     ended = false;
};

std::vector<Member> g_burst;
std::unordered_map<void*, size_t> g_at;   // a member by its actor, so a thousand ends stay cheap to hear
size_t g_heard = 0;
Clock::time_point g_first, g_last;

// The host leg's marks, taken before the end.
uint64_t g_scans = 0, g_begun = 0, g_ended = 0;
size_t   g_added = 0;
uint32_t g_number = 0;   // which burst the guest is asked about
int      g_again = 0;

void Judge(Leg& leg, uint32_t result) {
    const uint32_t stand = result & 0xFFu, notOnce = result >> kCountShift;
    if (leg.control) {
        if (stand != static_cast<uint32_t>(kBurst))
            return Fail("the check is blind: burst (%u of %d of the guest's copies stand with the handlers muted)",
                        stand, kBurst);
        for (const Member& m : g_burst) TellEnd(m.eid);
        return;
    }
    if (leg.held) return Fail("the host's element table still held some of the burst after its ends");
    if (stand) return Fail("%u of the guest's copies of the burst stand", stand);
    if (notOnce) Fail("%u of the burst's %d ids did not get exactly one PropDestroy at the guest", notOnce, kBurst);
}

}  // namespace

bool MakeBurst(void* me, int count) {
    DropBurst();
    const int side = count <= kBurst ? 10 : 32;
    g_burst.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        void* const prop = SpawnCup(Beside(me, 200.f + kSpacing * static_cast<float>(i / side),
                                           kSpacing * static_cast<float>(i % side - side / 2), 40.f));
        if (!prop) return false;
        Member m;
        m.ref.Set(prop);
        m.raw = prop;
        m.idx = R::InternalIndexOf(prop);
        g_at[prop] = g_burst.size();
        g_burst.push_back(m);
    }
    return true;
}

bool BurstEnrolled() {
    for (Member& m : g_burst) {
        if (m.eid) continue;
        const coop::element::ElementId eid = PT::GetPropElementIdForActor(m.raw);
        if (eid == coop::element::kInvalidId) return false;
        m.eid = static_cast<uint32_t>(eid);
    }
    return true;
}

bool BurstStands() {
    for (const Member& m : g_burst)
        if (!m.ref.Get()) return false;
    return !g_burst.empty();
}

bool EndBurst() {
    for (const Member& m : g_burst) {
        void* const a = m.ref.Get();
        if (!a || !E::SetActorLifeSpan(a, kLifeS)) return false;
    }
    return true;
}

void BurstHeard(void* actor, int32_t index) {
    if (g_burst.empty()) return;
    const auto it = g_at.find(actor);
    if (it == g_at.end()) return;
    Member& m = g_burst[it->second];
    if (m.idx != index || m.ended) return;
    m.ended = true;
    g_last = Clock::now();
    if (g_heard++ == 0) g_first = g_last;
}

bool BurstEnded() { return !g_burst.empty() && g_heard == g_burst.size(); }

int BurstHeld() {
    int held = 0;
    for (const Member& m : g_burst) {
        coop::element::Prop* const el = coop::element::PropMirrors().Get(m.eid);
        held += el && el->GetActor() == m.raw ? 1 : 0;
    }
    return held;
}

double BurstMs() { return std::chrono::duration<double, std::milli>(g_last - g_first).count(); }

void DropBurst() {
    for (const Member& m : g_burst)
        if (void* const a = m.ref.Get()) E::DestroyActor(a);
    g_burst.clear();
    g_at.clear();
    g_heard = 0;
}

void ResetBurst() {
    g_burst.clear();   // the world goes with the session: nothing is destroyed here
    g_at.clear();
    g_heard = 0;
    g_again = 0;
    RD::ScanWhenQueued(0);
}

bool BurstTick(Leg& leg, bool scanOrder) {
    Word w{};
    uint32_t v = 0;
    if (leg.step >= 1 && leg.step <= 3 && !BurstStands()) {
        DropBurst();
        Remake(leg, "a prop of the burst ended before its leg");
        return false;
    }
    // From the end on, an announced end that reads as a purge is the fault: said at once.
    if (!leg.control && leg.step >= 4 && RD::PurgeEpisodesBegun() != g_begun) {
        Fail("%d announced ends in one tick read as a purge", kBurst);
        return false;
    }
    switch (leg.step) {
    case 0: {
        void* const me = Me();
        if (!me) return false;
        if (!MakeBurst(me, kBurst)) {
            Invalid("a prop of the burst did not spawn");
            return false;
        }
        Step(leg, 1, "the burst's element ids");
        return false;
    }
    case 1:
        if (!BurstEnrolled()) return false;
        Send(Word::kBurstNew, ++g_number);
        for (const Member& m : g_burst) Send(Word::kBurstEid, m.eid);
        Step(leg, 2, "the guest's copies of the burst");
        return false;
    case 2:
        if (NextWord(w, v) && w == Word::kStands && v == g_number) Step(leg, 3, "the end");
        return false;
    case 3:
        g_begun = RD::PurgeEpisodesBegun();
        g_ended = RD::PurgeEpisodesEnded();
        g_added = RD::ReseedAdded();
        if (leg.control) ER::SetAll(ER::Red::Prop);
        if (scanOrder) RD::ScanWhenQueued(kBurst);
        if (!EndBurst()) {
            Invalid("the burst could not be ended");
            return false;
        }
        Step(leg, 4, "the burst's ends of play");
        return false;
    case 4:
        if (!BurstEnded()) return false;
        UE_LOGI("end-drill: the drain that handed out %d ends took %.2f ms", kBurst, BurstMs());
        if (leg.control) {
            Step(leg, 5, "the purge episode the muted ends read as");
        } else if (scanOrder) {
            if (RD::AnnouncedAtScan() < static_cast<size_t>(kBurst)) {
                Fail("the scan counted before it drained: %zu of %d prop ends were handed out by its own drain",
                     RD::AnnouncedAtScan(), kBurst);
                return false;
            }
            Step(leg, 6, "the guest's judgement");
            leg.held = BurstHeld() != 0;
            Send(Word::kBurstJudge);
        } else {
            g_scans = RD::ScanCount();
            Step(leg, 5, "a scan after the ends");
        }
        return false;
    case 5:
        if (leg.control) {
            if (RD::PurgeEpisodesBegun() == g_begun || RD::PurgeEpisodesEnded() == g_ended) return false;
            // A re-snapshot would sweep the guest's copies, and the control would see nothing.
            if (RD::ReseedAdded() != g_added) {
                ER::Clear();
                for (const Member& m : g_burst) TellEnd(m.eid);
                if (++g_again > kMaxAgain) {
                    Invalid("the re-seed after the muted burst re-snapshotted, %d times over", g_again);
                    return false;
                }
                Step(leg, 0, "a new burst");
                return false;
            }
        } else if (RD::ScanCount() == g_scans) {
            return false;
        }
        leg.held = !leg.control && BurstHeld() != 0;
        Send(Word::kBurstJudge);
        Step(leg, 6, "the guest's judgement");
        return false;
    case 6:
        if (!NextWord(w, v) || w != Word::kResult) return false;
        Judge(leg, v);
        return !Ended();
    default:
        return false;
    }
}

}  // namespace coop::dev::end_drill::detail
