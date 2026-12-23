// coop/dev/container_intent_drill_takes.cpp -- the container intent drill's takes arm (container_intent_drill=takes, BOTH
// peers); see coop/dev/container_intent_drill.h.
//   HOST   -- puts twelve drives into a backpack 600 cm before the client's puppet, says its id on drill chat, then
//             watches the client's takes. The first head its budget makes wait fails the arm at once; the client's done
//             line ends it, the arm passing when all twelve were granted and none waited.
//   CLIENT -- walks to the backpack with the director, opens it, and presses the screen's first slot twelve times, each
//             press sent when the one before is answered (the lane's one pending act).
// The red container_act_old_pace (HOST) serves at the old pace of 4 at once and 2 a second. Lines are tagged [CI-DRILL]
// and end in the arm's own `<role> takes PASS` or `<role> takes FAIL: <why>`; the verdict is also said on the rig's line.

#include "container_intent_drill_detail.h"
#include "container_route_drill_detail.h"

#include "coop/dev/container_fixture.h"
#include "coop/dev/container_pick.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_act_request.h"
#include "coop/props/container_contents_sync.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::container_intent_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
namespace CV = ue_wrap::container_view;
namespace CP = coop::dev::container_pick;
namespace DR = coop::director;
namespace DC = coop::dev::drill_chat;
namespace AH = coop::props::container_act_host;
namespace AR = coop::props::container_act_request;
namespace CC = coop::props::container_contents_sync;
namespace RD = coop::dev::container_route_drill::detail;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kFixtureLine = "ci-takes host fixture ";   // + "pack=<eid> count=<n>"
constexpr const char* kDoneLine    = "ci-takes client done ";    // + "committed=<n> aborted=<n> refused=<n>"
constexpr const char* kTag         = "container-intent";

constexpr int      kTakes         = 12;
constexpr int      kFillPerTick   = 4;
constexpr float    kPackAheadCm   = 600.f;   // the backpack before the client's puppet: the client must walk
constexpr int      kWalkDeadlineS = 150;
constexpr int      kRestChecks    = 4;
constexpr uint64_t kCheckEveryMs  = 250;
constexpr uint64_t kFillBoundMs   = 15000;   // a time bound only says INVALID
constexpr uint64_t kBindBoundMs   = 15000;
constexpr uint64_t kWaitBoundMs   = 300000;  // the host's fixture line to the client's done line
constexpr uint64_t kFindBoundMs   = 120000;  // the client's wait for the host's line, then for its mirror
constexpr uint64_t kOpenBoundMs   = 10000;
constexpr uint64_t kAnswerBoundMs = 15000;   // one ask to its answer: past the lane's own 10 s reply wait

// The arm measured nothing: a time bound passed on an event that did not come.
void Invalid(const char* fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGW("[CI-DRILL] %s takes INVALID: %s", Role(), buf);
    RV::Say(kTag, RV::Outcome::Invalid, "%s", buf);
    Finish();
}

// ---- the host -----------------------------------------------------------------------------------------------------

enum class HStep : uint8_t { WaitPeer, Fill, Bind, Watch };
HStep    g_hStep = HStep::WaitPeer;
uint64_t g_hMs = 0;
uint64_t g_hNextMs = 0;
int      g_hSlot = 0;
int      g_hAdded = 0;
uint32_t g_hEid = 0;
uint32_t g_hHeld0 = 0;
uint32_t g_hSeen = 0;                      // the grants charged to the bucket below
coop::net::IntentBucket g_hOldPace;        // the pace before {16, 12 a second}, charged once a grant beside the host's own
constexpr coop::net::IntentBudget kOldPace{4.0f, 2.0f};
bool g_hOldPaceHeld = false;               // the takes came fast enough for the old pace to have made one wait
ue_wrap::CachedObjRef g_hPack;

void HNext(HStep s) { g_hStep = s; g_hMs = ::GetTickCount64(); }
bool HExpired(uint64_t bound) { return ::GetTickCount64() - g_hMs > bound; }

void StepHostWaitPeer(const coop::net::Session& s) {
    for (int i = 1; i < coop::net::kMaxPeers && !g_hSlot; ++i)
        if (s.IsSlotWorldReady(i)) g_hSlot = i;
    if (!g_hSlot) return;
    void* puppet = coop::puppet_drive::Puppet(g_hSlot).GetActor();   // spawned once the peer's pose arrives
    FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) { g_hSlot = 0; return; }
    FVector fwd = E::GetActorForwardVector(puppet);
    if (fwd.X == 0.f && fwd.Y == 0.f) fwd = {1.f, 0.f, 0.f};
    void* cls = ue_wrap::asset_load::LoadObjectByPath(RD::kPackPath);
    void* pack = cls ? E::SpawnActor(cls, {at.X + fwd.X * kPackAheadCm, at.Y + fwd.Y * kPackAheadCm, at.Z + RD::kDropCm})
                     : nullptr;
    if (!pack || !ci::IsContainer(pack)) { Invalid("the backpack did not spawn as a container"); return; }
    g_hPack.Set(pack);
    HNext(HStep::Fill);
}

void StepHostFill() {
    void* pack = g_hPack.Get();
    void* inv = pack ? ci::InventoryOf(pack) : nullptr;
    if (!pack) { Invalid("the backpack died"); return; }
    if (!inv || !ci::ContentsSlot(inv)) {   // its inventory's own init binds the save slot's contents first
        if (HExpired(kFillBoundMs)) Invalid("the backpack's inventory never bound its contents slot");
        return;
    }
    void* cls = R::FindClass(RD::kDriveClass);
    FVector put{};
    if (!cls || !E::TryGetActorLocation(pack, put)) { Invalid("the drive's class or the backpack's place is unread"); return; }
    for (int n = 0; n < kFillPerTick && g_hAdded < kTakes; ++n) {
        void* drive = E::SpawnActor(cls, {put.X, put.Y, put.Z + 60.f});
        const bool took = drive && coop::dev::container_fixture::AddObject(pack, drive);
        if (drive) E::DestroyActor(drive);
        if (!took) { Invalid("the backpack took %d of %d drives", g_hAdded, kTakes); return; }
        ++g_hAdded;
    }
    if (g_hAdded == kTakes) HNext(HStep::Bind);
}

void StepHostBind() {
    void* pack = g_hPack.Get();
    const uint32_t eid = pack ? RD::EidOf(pack) : 0;
    const bool bound = eid && eid != static_cast<uint32_t>(coop::element::kInvalidId) && CC::SentBaselineKnown(eid);
    if (!bound || CountOf(eid) != kTakes) {
        if (HExpired(kBindBoundMs)) Invalid("the backpack was never bound and published with its %d records", kTakes);
        return;
    }
    g_hEid = eid;
    g_hHeld0 = AH::dev::BudgetHeld(static_cast<uint8_t>(g_hSlot));
    char say[96];
    std::snprintf(say, sizeof(say), "%spack=%u count=%d", kFixtureLine, eid, kTakes);
    DC::Say(say);
    UE_LOGI("[CI-DRILL] host takes fixture: the backpack eid=%u holds %d drives before slot %d", eid, kTakes, g_hSlot);
    HNext(HStep::Watch);
}

// Read every tick: the first head held is the FAIL, said then.
void StepHostWatch() {
    uint32_t grants = 0, gones = 0;
    AH::dev::Verdicts(g_hEid, grants, gones);
    const uint32_t held = AH::dev::BudgetHeld(static_cast<uint8_t>(g_hSlot)) - g_hHeld0;
    if (held) {
        RV::Say(kTag, RV::Outcome::Fail, "the host's budget made %u take(s) wait, %u grant(s) so far", held, grants);
        Fail("the host's budget made %u take(s) wait, %u grant(s) so far", held, grants);
        return;
    }
    for (; g_hSeen < grants; ++g_hSeen)
        if (!g_hOldPace.Take(kOldPace, coop::net::NowMs())) g_hOldPaceHeld = true;
    std::string rest;
    if (!DC::LiveRestOf(kDoneLine, &rest)) {
        if (HExpired(kWaitBoundMs)) Invalid("the client never said it was done (%u grant(s))", grants);
        return;
    }
    int committed = 0, aborted = 0, refused = 0;
    RD::IntAfter(rest, "committed", committed);
    RD::IntAfter(rest, "aborted", aborted);
    RD::IntAfter(rest, "refused", refused);
    UE_LOGI("[CI-DRILL] host takes: %u grant(s), %u gone, held %u; the client committed %d, aborted %d, refused %d; the "
            "backpack holds %d", grants, gones, held, committed, aborted, refused, CountOf(g_hEid));
    if (grants < static_cast<uint32_t>(kTakes) || committed != kTakes) {
        RV::Say(kTag, RV::Outcome::Fail, "%u of %d takes were granted, %d committed", grants, kTakes, committed);
        Fail("%u of %d takes were granted, %d committed (client refused %d)", grants, kTakes, committed, refused);
        return;
    }
    if (!g_hOldPaceHeld) {
        Invalid("the takes came too slowly to tell the paces apart: the old one would have held none");
        return;
    }
    RV::Say(kTag, RV::Outcome::Pass, "%u takes granted back to back, none waited for the budget", grants);
    UE_LOGI("[CI-DRILL] host takes PASS");
    Finish();
}

// ---- the client ---------------------------------------------------------------------------------------------------

enum class CStep : uint8_t { WaitLine, WaitMirror, Rest, Walk, WalkWait, OpenWait, Press, Answer };
CStep    g_cStep = CStep::WaitLine;
uint64_t g_cMs = 0;
uint64_t g_cNextMs = 0;
uint32_t g_cEid = 0;
int      g_cCount = 0;
FVector  g_cAt{};
int      g_cRest = 0;
int      g_asked = 0, g_done = 0, g_aborted = 0, g_refused = 0;
ue_wrap::CachedObjRef g_cPack;
std::shared_ptr<DR::BackgroundWalk> g_walk;

void CNext(CStep s) { g_cStep = s; g_cMs = ::GetTickCount64(); }
bool CExpired(uint64_t bound) { return ::GetTickCount64() - g_cMs > bound; }

void StepClientWaitLine() {
    std::string rest;
    int pack = 0;
    if (DC::LiveRestOf(kFixtureLine, &rest) && RD::IntAfter(rest, "pack", pack) && pack > 0 &&
        RD::IntAfter(rest, "count", g_cCount)) {
        g_cEid = static_cast<uint32_t>(pack);
        CNext(CStep::WaitMirror);
        return;
    }
    if (CExpired(kFindBoundMs)) Invalid("the host never said its fixture");
}

void StepClientWaitMirror() {
    void* pack = coop::element::LivePropActor(g_cEid);
    if (pack && CountOf(g_cEid) >= g_cCount && E::TryGetActorLocation(pack, g_cAt)) {
        g_cPack.Set(pack);
        g_cRest = 0;
        CNext(CStep::Rest);
        return;
    }
    if (CExpired(kFindBoundMs)) Invalid("the backpack's mirror never held %d records", g_cCount);
}

// The host's drive of the backpack (it falls and settles) is over once the mirror stays put for kRestChecks checks.
void StepClientRest() {
    void* pack = g_cPack.Get();
    FVector at{};
    if (!pack || !E::TryGetActorLocation(pack, at)) { Invalid("the backpack's mirror died"); return; }
    g_cRest = std::fabs(at.X - g_cAt.X) + std::fabs(at.Y - g_cAt.Y) + std::fabs(at.Z - g_cAt.Z) < 1.f ? g_cRest + 1 : 0;
    g_cAt = at;
    if (g_cRest >= kRestChecks) { CNext(CStep::Walk); return; }
    if (CExpired(kFindBoundMs)) Invalid("the backpack's mirror never came to rest");
}

void StepClientWalk() {
    g_walk = DR::StartBackgroundWalk(g_cAt, CP::kStandCm, kWalkDeadlineS, /*carry=*/false);
    CNext(CStep::WalkWait);
}

void StepClientWalkWait() {
    const int st = g_walk ? g_walk->state.load() : 2;
    if (st == 0) return;
    g_walk.reset();
    void* pack = g_cPack.Get();
    if (st != 1 || !pack) { Invalid("the walk to the backpack did not arrive"); return; }
    if (!CV::Open(pack)) { Invalid("openPropInv did not dispatch"); return; }
    CNext(CStep::OpenWait);
}

void StepClientOpenWait() {
    if (CV::Viewed() == g_cPack.Get()) {
        UE_LOGI("[CI-DRILL] client takes: the screen shows the backpack, %d records", CountOf(g_cEid));
        CNext(CStep::Press);
        return;
    }
    if (CExpired(kOpenBoundMs)) Invalid("the screen does not show the backpack after openPropInv");
}

void StepClientPress() {
    void* const slot = CV::Viewed() == g_cPack.Get() ? CV::FirstSlot(CV::InventoryScreen()) : nullptr;
    CV::Slot s{};
    if (!slot || !CV::ReadSlot(slot, s)) {
        if (CExpired(kOpenBoundMs)) Invalid("the open screen has no readable first slot after %d take(s)", g_asked);
        return;
    }
    g_containerBefore = CountOf(g_cEid);
    g_ownBefore = ue_wrap::inventory::LivePersonalStoreCount();
    g_takesBefore = AR::dev::LastTake().count;
    if (!PressAndCheck(slot)) return;
    ++g_asked;
    CNext(CStep::Answer);
}

// The answer: the lane's pending act closed, with a commit sent or a refusal.
void StepClientAnswer() {
    if (AR::dev::PendingId() != 0) {
        if (CExpired(kAnswerBoundMs)) Invalid("the take %d got no answer", g_asked);
        return;
    }
    const AR::dev::Take t = AR::dev::LastTake();
    if (t.count != g_takesBefore) {
        if (t.committed) ++g_done;
        else ++g_aborted;
    } else if (AR::dev::LastRefusal()) {
        ++g_refused;
    } else {
        Invalid("the take %d closed with no commit and no refusal", g_asked);
        return;
    }
    if (g_asked < kTakes) {
        CNext(CStep::Press);
        return;
    }
    char say[96];
    std::snprintf(say, sizeof(say), "%scommitted=%d aborted=%d refused=%d", kDoneLine, g_done, g_aborted, g_refused);
    DC::Say(say);
    UE_LOGI("[CI-DRILL] client takes: %d asked, %d committed, %d aborted, %d refused", g_asked, g_done, g_aborted, g_refused);
    Finish();
}

}  // namespace

void TakesHostTick(const coop::net::Session& session) {
    if (!g_hMs) HNext(HStep::WaitPeer);   // the first step's clock starts when the arm does, never at reset
    if (g_hStep == HStep::Watch) { StepHostWatch(); return; }
    const uint64_t now = ::GetTickCount64();
    if (now < g_hNextMs) return;
    g_hNextMs = now + kCheckEveryMs;
    switch (g_hStep) {
    case HStep::WaitPeer: StepHostWaitPeer(session); return;
    case HStep::Fill:     StepHostFill(); return;
    case HStep::Bind:     StepHostBind(); return;
    case HStep::Watch:    return;
    }
}

// The press and its answer are read every tick, so an ask goes as soon as the one before is answered.
void TakesClientTick() {
    if (!g_cMs) CNext(CStep::WaitLine);
    if (g_cStep != CStep::Press && g_cStep != CStep::Answer) {
        const uint64_t now = ::GetTickCount64();
        if (now < g_cNextMs) return;
        g_cNextMs = now + kCheckEveryMs;
    }
    switch (g_cStep) {
    case CStep::WaitLine:   StepClientWaitLine(); return;
    case CStep::WaitMirror: StepClientWaitMirror(); return;
    case CStep::Rest:       StepClientRest(); return;
    case CStep::Walk:       StepClientWalk(); return;
    case CStep::WalkWait:   StepClientWalkWait(); return;
    case CStep::OpenWait:   StepClientOpenWait(); return;
    case CStep::Press:      StepClientPress(); return;
    case CStep::Answer:     StepClientAnswer(); return;
    }
}

void TakesReset() {
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_hStep = HStep::WaitPeer;
    g_hMs = g_hNextMs = 0;
    g_hSlot = g_hAdded = 0;
    g_hEid = g_hHeld0 = g_hSeen = 0;
    g_hOldPace.Reset();
    g_hOldPaceHeld = false;
    g_hPack.Reset();
    g_cStep = CStep::WaitLine;
    g_cMs = g_cNextMs = 0;
    g_cEid = 0;
    g_cCount = g_cRest = 0;
    g_cAt = FVector{};
    g_asked = g_done = g_aborted = g_refused = 0;
    g_cPack.Reset();
}

}  // namespace coop::dev::container_intent_drill::detail
