// coop/dev/erie_drill_host.cpp -- the host's steps of the Erie drill: it lays an Erie hold ahead of its player (the
// forged arm a second one 40 m off), names the living Erie each mints to the acting slot once its element id stands,
// and judges a client's acts at the lane's own count of the asks it took and ran. See coop/dev/erie_drill.h.
//
// Each act arm names its red: feed, hit, cut and join -- erie_gate_off on the client (its act runs on its copy and no ask
// reaches the host, FAIL at the host); forged -- erie_reach_off on the host (the far hit runs, FAIL at the host). The
// mirror and pickup arms are judged on the client.

#include "erie_drill_detail.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop of a class)

#include "coop/creatures/erie_sync.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

namespace coop::dev::erie_drill::detail {

namespace CD = coop::dev::coffee_drill::detail;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace ES = coop::erie_sync;

namespace {

enum class HS { Start, WaitErie, WaitSlot, WaitActed, WaitServed, Done };
HS g_h = HS::Start;
ue_wrap::FVector g_near{}, g_far{};
uint32_t g_eid = 0, g_farEid = 0;
uint64_t g_stepAt = 0;
ES::Counts g_base;

void Go(HS s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs = kBoundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart(coop::net::Session& s, uint8_t slot) {
    return s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) && !coop::join_window_baseline::IsLateWindowOpen(slot);
}

// The living Erie within 500 cm of `at` that an element names: its id, or 0.
uint32_t NamedErieNear(const ue_wrap::FVector& at) {
    void* found[64];
    const int n = ue_wrap::world_instances::Find(L"eriePlushLive_C", found, 64);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector q{};
        if (!E::TryGetActorLocation(found[i], q)) continue;
        const float dx = q.X - at.X, dy = q.Y - at.Y;
        if (dx * dx + dy * dy > 500.f * 500.f) continue;
        const EL::ElementId e = EL::Registry::Get().EidForActor(found[i]);
        if (e != EL::kInvalidId) return static_cast<uint32_t>(e);
    }
    return 0;
}

bool Lay() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    g_near = ue_wrap::FVector{at.X + kAheadCm, at.Y, at.Z};
    if (!CD::SpawnProp(L"prop_erieHold_C", g_near, nullptr)) {
        Invalid("the Erie hold did not spawn");
        return true;
    }
    if (CurrentArm() == Arm::Forged) {
        g_far = ue_wrap::FVector{at.X + kFarCm, at.Y, at.Z};
        if (!CD::SpawnProp(L"prop_erieHold_C", g_far, nullptr)) {
            Invalid("the far Erie hold did not spawn");
            return true;
        }
    }
    Fact("laid an Erie hold %.0f cm ahead%s", kAheadCm, CurrentArm() == Arm::Forged ? ", and one 40 m off" : "");
    Go(HS::WaitErie);
    return true;
}

// The refusal reasons that rose since the base, for a FAIL's words.
std::string RoseSince(const ES::Counts& now) {
    std::string out;
    for (int w = 0; w < static_cast<int>(ES::Why::kCount); ++w)
        if (now.refusedBy[w] > g_base.refusedBy[w]) {
            if (!out.empty()) out += ", ";
            out += ES::WhyName(static_cast<ES::Why>(w));
        }
    return out.empty() ? "none" : out;
}

uint8_t OpOfArm() {
    switch (CurrentArm()) {
    case Arm::Hit: return ES::kHit;
    case Arm::Cut: return ES::kCut;
    default: return ES::kFeed;
    }
}

// The act arms' verdict, once the client's act is behind its ask: the lane took an ask from the slot and ran it.
void JudgeAct(const ES::Counts& c, uint8_t slot) {
    const uint8_t op = OpOfArm();
    if (c.served[slot] <= g_base.served[slot]) {
        if (Late("the slot's ask was taken and never judged")) return;
        return;
    }
    if (c.done[op] > g_base.done[op]) return Pass("the client's act on its copy ran on the host's Erie");
    Fail("the host refused the client's act (%s)", RoseSince(c).c_str());
}

// The forged arm's verdict: the malformed ask refused at its arrival, the two forged hits refused when judged, and no hit run.
void JudgeForged(const ES::Counts& c, uint8_t slot) {
    if (c.done[ES::kHit] > g_base.done[ES::kHit]) return Fail("a forged hit ran on the host's Erie (%u ran)", c.done[ES::kHit] - g_base.done[ES::kHit]);
    if (c.served[slot] < g_base.served[slot] + 2) {
        Late("the two forged hits were never both judged");
        return;
    }
    const auto rose = [&](ES::Why w) { return c.refusedBy[static_cast<int>(w)] > g_base.refusedBy[static_cast<int>(w)]; };
    if (!rose(ES::Why::Malformed) || !rose(ES::Why::NoErie) || !rose(ES::Why::OutOfReach))
        return Fail("a forged ask was not refused by its own reason (rose: %s)", RoseSince(c).c_str());
    Pass("the three forged asks were each refused by their own reason and no hit ran");
}

}  // namespace

void HostTick(coop::net::Session& s) {
    const uint8_t slot = ActingSlot();
    switch (g_h) {
    case HS::Start:
        if (!coop::players::Registry::Get().Local()) return;
        if (CurrentArm() != Arm::Join && !MayStart(s, slot)) return;
        Lay();
        return;
    case HS::WaitErie:
        if (!g_eid) g_eid = NamedErieNear(g_near);
        if (CurrentArm() == Arm::Forged && !g_farEid) g_farEid = NamedErieNear(g_far);
        if (!g_eid || (CurrentArm() == Arm::Forged && !g_farEid)) {
            Late("no living Erie with an element id stood where the hold was laid");
            return;
        }
        Fact("the hold's living Erie is eid %u%s", g_eid, g_farEid ? " (and the far one's)" : "");
        Go(HS::WaitSlot);
        return;
    case HS::WaitSlot:
        if (!MayStart(s, slot)) {
            // The join arm's joiner is launched only once slot 1 has joined, minutes after the Erie stood.
            Late("the acting slot's world never became whole", CurrentArm() == Arm::Join ? kBoundMs * 4 : kBoundMs);
            return;
        }
        g_base = ES::GetCounts();
        DM::SendToSlot(s, slot, DM::Tag::kErie, kData | g_eid);
        if (g_farEid) DM::SendToSlot(s, slot, DM::Tag::kErie, kData | g_farEid);
        Fact("named the Erie to slot %u", static_cast<unsigned>(slot));
        Go(HS::WaitActed);
        return;
    case HS::WaitActed:
        if (!PeerSaid(kActed)) {
            Late("the client never acted");
            return;
        }
        if (CurrentArm() == Arm::Mirror || CurrentArm() == Arm::PickUp) {
            Late("the client never said its verdict");
            return;
        }
        // The marker is behind the client's ask on the one ordered stream: an ask not taken by now was never sent.
        if (CurrentArm() != Arm::Forged && ES::GetCounts().received[slot] <= g_base.received[slot])
            return Fail("no ask of slot %u reached the host: its act ran on its own copy", static_cast<unsigned>(slot));
        Go(HS::WaitServed);
        return;
    case HS::WaitServed: {
        const ES::Counts c = ES::GetCounts();
        if (CurrentArm() == Arm::Forged) JudgeForged(c, slot);
        else JudgeAct(c, slot);
        return;
    }
    case HS::Done:
        return;
    }
}

void HostOnDisconnect() {
    // The act arms are done in one life; a client leaving before its verdict leaves this one to the bound.
}

}  // namespace coop::dev::erie_drill::detail
