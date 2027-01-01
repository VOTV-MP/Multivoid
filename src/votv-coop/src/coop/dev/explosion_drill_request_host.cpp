// coop/dev/explosion_drill_request_host.cpp -- see coop/dev/explosion_drill_internal.h.
//
// The request arms' host half. The host does not walk: it holds the gamemode's fungun rule from its session start
// (a client's launcher in hand runs on the host's world rule) and judges its own request-lane and capture counters,
// as deltas against the baseline it took before the client could send. Past a reading's want is a failure at once;
// short of it is only not yet, until the bound, which says INVALID. Every refusal reason, the shots the cap evicted and the
// ones that aged out unrequested stay at 0 but where the arm names them. In the arms whose item's fuse runs from the take, the
// host's own copy of it counts too, so no PASS until that copy is gone or the client's hand is empty of it. The client's half is
// explosion_drill_request.cpp.

#include "coop/dev/explosion_drill_internal.h"

#include "explosion_drill_source.h"  // Guard, g_src (co-located private header)

#include "coop/dev/drill_hand.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"

#include <chrono>
#include <cstdint>

namespace coop::dev::explosion_drill::detail {

namespace ES = coop::explosion_sync;
namespace ER = coop::explosion_request;
namespace SH = coop::shots;

namespace {

constexpr const char* kAcceptedNames[3] = {"requestsAccepted[projectile]", "requestsAccepted[hand]",
                                           "requestsAccepted[self]"};

// The arms whose fuse runs from the take: how much the host cuts its copy's fuse, so the copy reaches its end before the
// client's own. Left alone the two end within a frame or so of each other, and the emptied hand can take the copy down first.
constexpr float kCopyLeadS = 2.f;

struct Host {
    bool              began = false, guarded = false, said = false;
    bool              lit = false;  // the host's copy was read with its fuse running, and cut by kCopyLeadS
    ES::Counters      sync0{};
    ER::Counters      req0{};
    SH::LaneCounters  shots0{};
    Clock::time_point at{};
};
Host g_h;

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

// The class the client holds in an arm whose item's fuse runs from the take; null for every other arm.
const wchar_t* LitClassOf(Arm arm) {
    if (arm == Arm::RequestHandRelit) return L"prop_lemonade_C";
    if (arm == Arm::RequestHandAntique) return L"prop_grenade_a_C";
    return nullptr;
}

// The host's copy of the client's item, read once: the lemonade when the client's record is written into it, the antique
// grenade, which counts from its birth and records no fuse, when it stands. A copy with no running fuse proves nothing: false,
// and the arm is INVALID before any blast. A running one is cut by kCopyLeadS.
bool CutCopyFuse(Arm arm, const char* name) {
    namespace HR = coop::hand_record_sync;
    Host& h = g_h;
    const wchar_t* const cls = LitClassOf(arm);
    if (h.lit || !cls) return true;
    if (arm == Arm::RequestHandRelit && (!HR::Settled(1) || !HR::StoredClassIs(1, cls))) return true;
    void* const copy = coop::hand_item::MirrorActorForSlot(1);
    if (!copy || !coop::hand_item::HeldClassIs(1, cls)) return true;
    float fuse = 0.f;
    if (!ReadFloat(copy, L"timer", fuse) || !(fuse > kCopyLeadS) || !WriteFloat(copy, L"timer", fuse - kCopyLeadS)) {
        Warn("ABANDONED INVALID host arm=%s the copy carries no fuse long enough to run (timer=%.2f)", name, fuse);
        return false;
    }
    h.lit = true;
    Info("host arm=%s the copy carries the running fuse, timer=%.2f, cut by %.0f s", name, fuse, kCopyLeadS);
    return true;
}

}  // namespace

bool RequestHostBegin() {
    Host& h = g_h;
    if (!h.began) {
        h.began = true;
        h.sync0 = ES::GetCounters();
        h.req0 = ER::GetCounters();
        h.shots0 = SH::GetCounters();
        SnapshotPre();  // the projectiles the arm's PASS waits out are the ones born after this
    }
    if (!h.guarded) {
        g_src.host = true;
        h.guarded = Guard(true) == nullptr;  // a member that did not resolve is said once
    }
    return h.guarded;
}

bool RequestHostTick(Arm arm) {
    Host& h = g_h;
    const RequestWant& w = RequestWantOf(arm);
    const ES::Counters s = ES::GetCounters();
    const ER::Counters c = ER::GetCounters();
    const SH::LaneCounters sh = SH::GetCounters();
    if (h.at == Clock::time_point{}) h.at = Clock::now();
    // The client's hand names the rapid launcher: the host says whether it lists that class (nothing is staged for it).
    if (arm == Arm::RequestRocketRapid && !h.said && coop::hand_item::HeldClassIs(1, coop::dev::drill_hand::kRapidCls)) {
        h.said = true;
        coop::dev::drill_hand::SayListedOnHost(coop::dev::drill_hand::kRapidCls);
    }
    const char* name = RequestArmName(arm);
    if (!CutCopyFuse(arm, name)) {
        Unguard();
        return true;
    }
    uint64_t accepted = 0;
    Miss     m;
    Compare(m, "shotsJudged", sh.judged - h.shots0.judged, w.shots);
    for (int k = 0; k < 3; ++k) {
        const uint64_t in = c.requestsAccepted[k] - h.req0.requestsAccepted[k];
        accepted += in;
        Compare(m, kAcceptedNames[k], in, w.kind[k]);
    }
    const uint64_t captured = s.captured - h.sync0.captured;
    Compare(m, "captured", captured, w.blasts);
    Compare(m, "ringEvicted", sh.ringEvicted - h.shots0.ringEvicted, 0);
    Compare(m, "ringExpired", sh.ringExpired - h.shots0.ringExpired, w.expired);
    Compare(m, "shotsRefused", sh.refused - h.shots0.refused, 0);
    Compare(m, "rpgEnvelopeRefused", sh.rpgEnvelopeRefused - h.shots0.rpgEnvelopeRefused, 0);
    for (int r = 0; r < static_cast<int>(ER::Refusal::Count); ++r)
        Compare(m, ER::RefusalName(static_cast<ER::Refusal>(r)), c.refused[r] - h.req0.refused[r], 0);
    // Equal counters are not the end: the arm's rockets and sticky bombs must be gone too, so a second blast after the
    // first is still read.
    if (!m.name) {
        const int standing = Count(kRocketCls, true) + Count(kBombCls, true);
        if (standing > 0) m = Miss{"projectiles standing", static_cast<uint64_t>(standing), 0, false};
    }
    // A copy that counts its own fuse can still blast after the ask's: no PASS while it stands in the client's hand.
    const wchar_t* const lit = LitClassOf(arm);
    if (!m.name && lit && coop::hand_item::MirrorActorForSlot(1) && coop::hand_item::HeldClassIs(1, lit))
        m = Miss{"the host's copy still in the client's hand", 1, 0, false};
    // A counter past its want is the event that fails the arm; a counter still short when the bound ends only says the
    // arm could not judge.
    if (m.over) {
        Warn("FAIL host arm=%s %s got=%llu want=%llu", name, m.name, U(m.got), U(m.want));
        Unguard();
        return true;
    }
    if (m.name && Past(h.at, kJudgeBound)) {
        Warn("ABANDONED INVALID host arm=%s %s got=%llu want=%llu within the bound", name, m.name, U(m.got), U(m.want));
        Unguard();
        return true;
    }
    if (m.name) return false;
    if (lit && !h.lit) {
        Warn("ABANDONED INVALID host arm=%s its copy of the client's item was never seen with a running fuse", name);
        Unguard();
        return true;
    }
    const uint64_t waited = (c.waited - h.req0.waited) + (sh.waited - h.shots0.waited);
    if (waited < w.waitedMin) {
        // The hand lane kept up with the client's swaps, so the shot never had to wait: the arm showed nothing.
        Warn("ABANDONED INCONCLUSIVE arm=%s waited=%llu want>=%u (the hand lane kept up)", name, U(waited),
             static_cast<unsigned>(w.waitedMin));
        Unguard();
        return true;
    }
    Info("host DONE PASS arm=%s accepted=%llu captured=%llu", name, U(accepted), U(captured));
    Unguard();
    return true;
}

void RequestHostReset() {
    Unguard();
    g_h = Host{};
}

}  // namespace coop::dev::explosion_drill::detail
