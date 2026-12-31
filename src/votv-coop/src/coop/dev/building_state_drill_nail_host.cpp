// coop/dev/building_state_drill_nail_host.cpp -- the building state drill's nail steps, the host's half: the order of the
// steps, each one waiting on the lane's send, the boxes' rest and the first client's word before the next act. The acts are
// building_state_drill_nail_acts.cpp. The first client judges n1..n8 at the marks; the rejoined client judges n9. See
// coop/dev/building_state_drill.h and building_state_drill_nail_client.cpp.

#include "building_state_drill_nail_host.h"

#include "build_state_probe_detail.h"  // PutHeldNail: the held nail's act

#include "coop/building/building_nail.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/building_state_drill.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/element/death_seam.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/local_streams.h"
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_hold_claim.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/prop_syncer_host.h"
#include "coop/props/remote_prop.h"
#include "coop/save/join_window_baseline.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cstdint>
#include <string>

namespace coop::dev::building_state_drill::detail::nail {
namespace {

namespace BP = coop::dev::build_state_probe::detail;
namespace CJ = coop::dev::constraint_join_drill::detail;
namespace DG = coop::dev::drill_ground;
namespace PD = coop::prop_drive_host;
namespace PS = harness::autotest::peer_signal;
namespace BS = coop::building_state;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;
using ue_wrap::FVector;
using namespace host;

enum class Phase : uint8_t {
    WaitClients,
    MoveHost, MoveClient,
    N1Start, N1Rest, N1Nailed, N1Told,
    N2Carry, N2Told,
    N3Carry, N3Told,
    N4Wait, N4Told,
    N6Start, N6Rest, N6Nailed, N6Linked, N6Destroyed, N6Told,
    N7Start, N7Rest, N7Carry, N7Told, N7Box2, N7Hammer, N7Told2,
    N8Start, N8Rest, N8Nailed, N8Told, N8HostWalk, N8HostGrab,
    N8WallStart, N8WallBorn, N8WallRest, N8WallNailed, N8WallTold,
    N9Start, N9Rest, N9Capture, N9Again, N9AgainRest, N9Nailed, N9Ready, N9Told
};


Phase g_phase = Phase::WaitClients;
constexpr int kHostWalkS = 120;
std::shared_ptr<coop::director::BackgroundWalk> g_hostWalk;
std::unique_ptr<coop::director::AimedGrab> g_hostGrab;
uint32_t g_hostLetGos0 = 0;
bool g_hostGrabbed = false;

// n8's guard arms: the first client's swing at the pinned box, as the host served it.
struct GuardSwing {
    bool seen = false, served = false;
    std::string why;
} g_swing;
bool     g_swingJudged = false;
bool     g_handSaid = false;   // the crowbar was seen in slot 1's hand, and `bsd-n8hand` says so
uint32_t g_pinRefused0 = 0;
FVector  g_pinnedAt{};
constexpr float kPlaceCm = 1.f;   // a box that moved more than this under the refused swing did not stand

void OnGuardSwing(uint32_t eid, bool served, const char* reason) {
    if (g_swing.seen || eid != g.box[0].eid) return;
    g_swing.seen = true;
    g_swing.served = served;
    g_swing.why = reason ? reason : "";
}

// The swing comes ahead of the claim: the election refuses it for the pin, and the box stands where it stood once the
// row that converges the client's copy has closed. True once judged; `bsd-n8swung` lets the client go on.
bool JudgeGuardSwing(uint64_t now) {
    if (!g_swing.seen) {
        Bounded(now, "n8: no swing of the first client's reached the host");
        return false;
    }
    coop::hit_intent::dev::SetServedObserver(nullptr);
    if (g_swing.served) {
        End(Outcome::Fail, "n8: the host elected slot 1 to sync the box nailed to the ground on its swing");
        return false;
    }
    if (coop::prop_syncer_host::dev::PinnedElectionRefusals() == g_pinRefused0) {
        End(Outcome::Invalid, "n8: the host refused slot 1's swing at the box short of the pin: %s", g_swing.why.c_str());
        return false;
    }
    void* const box = g.box[0].ref.Get();
    FVector at{};
    if (!box || !E::TryGetActorLocation(box, at)) {
        End(Outcome::Invalid, "n8: the pinned box is gone under the swing");
        return false;
    }
    if (PD::ContextOf(box, g.box[0].eid).open) {
        Bounded(now, "n8: the refused swing's row to close");
        return false;
    }
    const float moved = DG::Dist(at, g_pinnedAt);
    if (moved > kPlaceCm) {
        End(Outcome::Fail, "n8: the nailed box moved %.1f cm under the refused swing", static_cast<double>(moved));
        return false;
    }
    UE_LOGI("%s n8: election refused: a nail pins the prop, and the box stood (%.2f cm)", kLog, static_cast<double>(moved));
    PS::Mark("bsd-n8swung");
    return true;
}

void Enter(Phase p) {
    g_phase = p;
    g.phaseMs = coop::net::NowMs();
    ForgetSends();
}

}  // namespace

bool PeerSaid(const char* base, int slot) {
    std::string text;
    return PS::Peek((std::string(base) + "-" + std::to_string(slot)).c_str(), text);
}

bool SlotReady(N::Session& s, int slot) {
    return s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot);
}

void HostTick(N::Session& session) {
    const uint64_t now = coop::net::NowMs();
    if (g.phaseMs == 0) g.phaseMs = now;
    WatchSends();
    if (IsNailHitArm()) {
        HitHostTick(session);
        return;
    }
    FVector spot{};
    switch (g_phase) {
    case Phase::WaitClients:
        if (!SlotReady(session, 1) || !PeerSaid("bsd-ready", 1) ||
            (!IsNailGuardArm() && (!SlotReady(session, 2) || !PeerSaid("bsd-ready", 2)))) {
            Bounded(now, "no word that every client's replay settled");
            return;
        }
        // The host's body streams no push: a body's row on a box would stand for the join's carry of the pair.
        if (!coop::config::ResolveFlag(::coop::config_registry::rows::body_push_off)) {
            End(Outcome::Invalid, "body_push_off must be set (VOTVCOOP_BODY_PUSH_OFF=1) on every peer");
            return;
        }
        g.boxCls = ue_wrap::asset_load::LoadObjectByPath(CJ::kBoxPath);
        g.nailCls = ue_wrap::asset_load::LoadObjectByPath(CJ::kNailPath);
        if (!g.boxCls || !g.nailCls) {
            End(Outcome::Invalid, "a class did not load (box=%d nail=%d)", g.boxCls ? 1 : 0, g.nailCls ? 1 : 0);
            return;
        }
        PD::SetEndListener(&OnEnd);
        coop::element::death_seam::Subscribe(coop::element::ElementType::Building, &OnNailEnd);
        Enter(Phase::MoveHost);
        return;

    // ---- the move: a fresh game stands the host on the KPP gate's booth, so each body walks to the base bed before n1's ground ----
    case Phase::MoveHost:
        if (!g.bedWalk) {
            g.bedWalk = StartBedWalk("the host");  // null: INVALID said
            return;
        }
        if (BedWalkState(*g.bedWalk, "the host") <= 0) return;
        PS::Mark("bsd-bed-go");  // the first client walks next, so it stands beside the host and not on it
        Enter(Phase::MoveClient);
        return;
    case Phase::MoveClient:
        if (!PeerSaid("bsd-bed", 1)) {
            Bounded(now, "no word of the first client at the base bed");
            return;
        }
        Enter(IsNailGuardArm() ? Phase::N8Start : Phase::N1Start);
        return;

    // ---- n1: a pair nailed ----
    case Phase::N1Start:
        if (!Due(now) || !FindGround(spot) || !SpawnPair(spot, "N1")) return;
        RestartRest();
        Enter(Phase::N1Rest);
        return;
    case Phase::N1Rest:
        if (!Rested(now, "n1: the pair at rest")) return;
        // n2 and n3 carry box A of this pair: a spot the grab cannot see it from is refused before the nail goes in.
        switch (CheckGrabSight("N1", g.pairSpot, nullptr)) {
        case Sight::Clear: break;
        case Sight::Again: Enter(Phase::N1Start); return;
        case Sight::Ended: return;
        }
        switch (NailPair("N1")) {
        case Nailed::Yes: Enter(Phase::N1Nailed); break;
        case Nailed::Again: Enter(Phase::N1Start); break;
        case Nailed::Ended: break;
        }
        return;
    case Phase::N1Nailed:
        if (!BirthSent()) {
            Bounded(now, "n1: the lane sent no birth of the nail");
            return;
        }
        if (!Refresh() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n1: the pair at rest after the nail");
            return;
        }
        g.nail1 = g.nail;
        g.nail1Eid = g.nailEid;
        g.p1[0] = g.box[0].ref;
        g.p1[1] = g.box[1].ref;
        if (SayNail(kStepPair, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N1Told);
        return;
    case Phase::N1Told:
        if (!PeerSaid("bsd-n1", 1)) {
            Bounded(now, "n1: no word of the first client judging the mark");
            return;
        }
        ClearEnded();
        BeginCarry(CJ::kCarryCm);
        Enter(Phase::N2Carry);
        return;

    // ---- n2: the host carries A and lets go ----
    case Phase::N2Carry:
        if (CarryRested(now, "n2: both boxes' rows to close and the pair to rest") &&
            SayNail(kStepHostCarry, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get()))
            Enter(Phase::N2Told);
        return;
    case Phase::N2Told:
        if (!PeerSaid("bsd-n2", 1)) {
            Bounded(now, "n2: no word of the first client judging the mark");
            return;
        }
        coop::remote_prop::SetReleaseListener(&OnRelease);
        g.letGo = false;
        g.watchRelease = true;
        if (SayNail(kStepClientGo, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N3Carry);
        return;

    // ---- n3: the first client carries A and lets go ----
    case Phase::N3Carry:
        if (!Refresh()) return;
        if (!g.letGo || !AllEnded() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n3: the first client's carry, both boxes' rows to close and the pair to rest");
            return;
        }
        coop::remote_prop::SetReleaseListener(nullptr);
        g.watchRelease = false;
        if (SayNail(kStepClientCarry, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N3Told);
        return;
    case Phase::N3Told:
        if (!PeerSaid("bsd-n3", 1)) {
            Bounded(now, "n3: no word of the first client judging the mark");
            return;
        }
        if (!RunBrokenBody(g.nail.Get())) {
            End(Outcome::Invalid, "n4: the nail's constraint-broken body did not run");
            return;
        }
        UE_LOGI("%s n4 ran the nail's constraint-broken body", kLog);
        Enter(Phase::N4Wait);
        return;

    // ---- n4: the broken body ----
    case Phase::N4Wait:
        if (!HasSent(N::kBuildingStateState, g.nailEid)) {
            Bounded(now, "n4: the lane sent no state of the broken nail");
            return;
        }
        if (SayNail(kStepBroken, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N4Told);
        return;
    case Phase::N4Told:  // the first client's own addDamage and d2 (n5) follow its judgement of the mark, with no word from here
        if (!PeerSaid("bsd-n5", 1)) Bounded(now, "n4: no word of the first client judging the mark and its own calls (n5)");
        else Enter(Phase::N6Start);
        return;

    // ---- n6: an end destroyed ----
    case Phase::N6Start:
        if (!Due(now) || !FindGround(spot) || !SpawnPair(spot, "N6")) return;
        RestartRest();
        Enter(Phase::N6Rest);
        return;
    case Phase::N6Rest:
        if (!Rested(now, "n6: the pair at rest")) return;
        switch (NailPair("N6")) {
        case Nailed::Yes: Enter(Phase::N6Nailed); break;
        case Nailed::Again: Enter(Phase::N6Start); break;
        case Nailed::Ended: break;
        }
        return;
    case Phase::N6Nailed:
        if (!BirthSent()) {
            Bounded(now, "n6: the lane sent no birth of the nail");
            return;
        }
        if (!Refresh() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n6: the pair at rest after the nail");
            return;
        }
        if (SayNail(kStepPair2, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N6Linked);
        return;
    case Phase::N6Linked:
        if (!PeerSaid("bsd-n6a", 1)) {
            Bounded(now, "n6: no word of the first client's copy linking");
            return;
        }
        // The mark waits on the host's own events, never on the lane's send of the destroy: the nail's end (the death seam,
        // OnNailEnd) and the drop's PropSpawn going out (armed here, before the box's destroy makes the drop).
        g.nailDead = false;
        coop::host_spawn_watcher::dev::ArmSpawnRecord(true);
        if (!E::TryGetActorLocation(g.nail.Get(), g.spot) || !E::DestroyActor(g.box[1].ref.Get())) {
            End(Outcome::Invalid, "n6: the host could not destroy the pair's second box");
            return;
        }
        UE_LOGI("%s n6 destroyed the pair's second box", kLog);
        Enter(Phase::N6Destroyed);
        return;
    case Phase::N6Destroyed: {
        if (!g.nailDead || !Due(now)) {
            Bounded(now, "n6: the end of the host's nail and the host's drop");
            return;
        }
        void* drop = DG::NearestOf(kDropClass, g.spot, kDropWithinCm);
        const uint32_t dropEid = drop ? BP::EidOf(drop) : 0u;
        if (!dropEid || !coop::host_spawn_watcher::dev::SpawnSent(dropEid)) {
            Bounded(now, "n6: the end of the host's nail and the host's drop");
            return;
        }
        coop::host_spawn_watcher::dev::ArmSpawnRecord(false);
        if (SayNail(kStepEndGone, nullptr, g.nailEid, g.box[0].ref.Get(), drop, dropEid)) Enter(Phase::N6Told);
        return;
    }
    case Phase::N6Told:
        if (!PeerSaid("bsd-n6", 1)) Bounded(now, "n6: no word of the first client judging the mark");
        else Enter(Phase::N7Start);
        return;

    // ---- n7: a single nail carried, then paired by the hammer ----
    case Phase::N7Start: {
        // The carry runs west (BeginCarry): the box starts at the square's east side, so box A, the nail, the carry's end and
        // box 2 all lie over the one level, clear floor the footprint measured.
        if (!Due(now) || !FindGround(spot, kHeldAheadCm)) return;
        UE_LOGI("%s n7 starts at (%.1f,%.1f,%.1f): the level footprint's centre is %.0f cm west of it", kLog,
                static_cast<double>(spot.X), static_cast<double>(spot.Y), static_cast<double>(spot.Z),
                static_cast<double>(kHeldAheadCm));
        g.pairSpot = {spot.X - kHeldAheadCm, spot.Y, spot.Z};  // the spot a refusal keeps away from is the footprint's centre
        void* nl = nullptr;
        void* box = nullptr;
        if (!BP::PutHeldNail("n7", "N7", g.nailCls, g.boxCls, {spot.X, spot.Y, spot.Z + kLiftCm}, nl, box, kHeldNailCm) || !nl || !box) {
            End(Outcome::Invalid, "n7: the single box and its nail did not stand");
            return;
        }
        SetBoxes(box, nullptr);
        g.nail.Set(nl);
        g.nailEid = 0;
        RestartRest();
        Enter(Phase::N7Rest);
        return;
    }
    case Phase::N7Rest:
        if (!Refresh()) return;
        g.nailEid = EidOf(g.nail.Get());
        if (!g.nailEid || !HasSent(N::kBuildingStateBirth, g.nailEid) || !AllBound() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n7: the lane's birth of the single nail and the box at rest");
            return;
        }
        switch (CheckGrabSight("n7", g.pairSpot, g.nail.Get())) {
        case Sight::Clear: break;
        case Sight::Again: Enter(Phase::N7Start); return;
        case Sight::Ended: return;
        }
        g.nRefused = 0;
        BeginCarry(kHeldCarryCm);
        Enter(Phase::N7Carry);
        return;
    case Phase::N7Carry:
        if (CarryRested(now, "n7: the box's row to close and the box to rest") &&
            SayNail(kStepSingle, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.nail.Get()))
            Enter(Phase::N7Told);
        return;
    case Phase::N7Told:
        if (!PeerSaid("bsd-n7a", 1)) {
            Bounded(now, "n7: no word of the first client judging the mark");
            return;
        }
        if (PlaceSecondBox()) Enter(Phase::N7Box2);
        return;
    case Phase::N7Box2:
        if (!Rested(now, "n7: the second box at rest")) return;
        switch (CheckBox2Line()) {
        case Line::On: break;
        case Line::Replaced: Enter(Phase::N7Box2); return;
        case Line::Ended: return;
        }
        if (!CallDamage(g.nail.Get())) {
            End(Outcome::Invalid, "n7: addDamage did not run on the host's nail");
            return;
        }
        UE_LOGI("%s n7 called addDamage on the single nail", kLog);
        Enter(Phase::N7Hammer);
        return;
    case Phase::N7Hammer: {
        void* nl = g.nail.Get();
        if (!nl) {
            End(Outcome::Invalid, "n7: the hammer ended the nail: its re-trace found nothing or the box");
            return;
        }
        if (!HasSent(N::kBuildingStateState, g.nailEid)) {
            Bounded(now, "n7: the lane sent no state of the hammered nail");
            return;
        }
        BS::NailSuffix ends;
        if (!coop::building_nail::SuffixOf(nl, ends) || ends.eidB == 0) {
            End(Outcome::Invalid, "n7: the hammer's re-trace did not pair the nail with the second box (ends %u,%u)", ends.eidA, ends.eidB);
            return;
        }
        if (SayNail(kStepHammer, nl, g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get())) Enter(Phase::N7Told2);
        return;
    }
    case Phase::N7Told2:
        if (!PeerSaid("bsd-n7b", 1)) Bounded(now, "n7: no word of the first client judging the mark");
        else Enter(Phase::N8Start);
        return;

    // ---- n8: a box pinned to the Landscape ----
    case Phase::N8Start: {
        if (!Due(now)) return;
        FVector at{};
        if (!FindLandscape(at)) return;
        void* box = E::SpawnActor(g.boxCls, at);
        if (!box) {
            End(Outcome::Invalid, "n8: the box did not stand");
            return;
        }
        SetBoxes(box, nullptr);
        RestartRest();
        Enter(Phase::N8Rest);
        return;
    }
    case Phase::N8Rest:
        if (Rested(now, "n8: the box at rest") && NailDown()) Enter(Phase::N8Nailed);
        return;
    case Phase::N8Nailed:
        if (!BirthSent()) {
            Bounded(now, "n8: the lane sent no birth of the nail");
            return;
        }
        if (!Refresh() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n8: the box at rest after the nail");
            return;
        }
        if (IsNailGuardArm()) {
            void* const box = g.box[0].ref.Get();
            if (!box || !E::TryGetActorLocation(box, g_pinnedAt)) {
                End(Outcome::Invalid, "n8: the pinned box's place did not read");
                return;
            }
            g_pinRefused0 = coop::prop_syncer_host::dev::PinnedElectionRefusals();
            coop::hit_intent::dev::SetServedObserver(&OnGuardSwing);
        }
        if (SayNail(kStepPinned, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.nail.Get())) Enter(Phase::N8Told);
        return;
    case Phase::N8Told:
        if (IsNailGuardArm() && !g_swingJudged) {
            // The client swings only once the hand state the judge reads has landed here.
            if (!g_handSaid) {
                if (coop::hand_item::HeldItem(1) != L"crowbar") {
                    Bounded(now, "n8: the crowbar never showed in slot 1's hand");
                    return;
                }
                g_handSaid = true;
                PS::Mark("bsd-n8hand");
            }
            g_swingJudged = JudgeGuardSwing(now);
            if (!g_swingJudged) return;
        }
        // A client's grab of the pinned box that nobody refuses ends in the host's drive of it for that client.
        if (void* const box = g.box[0].ref.Get(); box && coop::remote_prop::DrivingSlotOf(box) == 1) {
            End(Outcome::Fail, "n8: the host took slot 1's grab of the box nailed to the ground and drives it");
            return;
        }
        if (!PeerSaid("bsd-n8", 1)) {
            Bounded(now, "n8: no word of the first client judging the mark");
            return;
        }
        if (IsNailGuardArm()) {
            Enter(Phase::N8HostWalk);
            return;
        }
        Enter(Phase::N8WallStart);
        return;

    // ---- the guard arms' last leg: the host's own hand takes the nailed box and keeps it ----
    case Phase::N8HostWalk: {
        void* const box = g.box[0].ref.Get();
        if (!box) {
            End(Outcome::Invalid, "n8: the nailed box is gone before the host's grab");
            return;
        }
        if (!g_hostWalk) {
            FVector at{};   // the side the client does not stand on
            if (!CJ::StandOf(box, FVector{1.f, 0.f, 0.f}, at) ||
                !(g_hostWalk = coop::director::StartBackgroundWalk(at, CJ::kStandReachCm, kHostWalkS, false, box)))
                End(Outcome::Invalid, "n8: the host's walk to the nailed box did not start");
            return;
        }
        const int ws = g_hostWalk->state.load();   // 0 running, 1 arrived, 2 failed
        if (ws == 0) return;
        if (ws != 1) {
            End(Outcome::Invalid, "n8: the host's walk to the nailed box did not arrive");
            return;
        }
        g_hostLetGos0 = coop::prop_hold_claim::DrillLetGos();
        g_hostGrab = std::make_unique<coop::director::AimedGrab>(coop::players::Registry::Get().Local(), box);
        Enter(Phase::N8HostGrab);
        return;
    }
    case Phase::N8HostGrab: {
        // The new-held edge is where a grab is let go; past it the pose stream holds the box as the held prop.
        if (coop::prop_hold_claim::DrillLetGos() > g_hostLetGos0) {
            End(Outcome::Fail, "n8: the host's own grab of the box nailed to the ground was taken out of its hand");
            return;
        }
        if (coop::local_streams::LastHeldActor() == g.box[0].ref.Get()) {
            End(Outcome::Pass, "a client's push and grab of a box nailed to the ground were both refused, and the host's own "
                               "grab of it was kept");
            return;
        }
        if (!g_hostGrabbed) {
            const coop::director::GrabState st = g_hostGrab->Tick();
            g_hostGrabbed = st == coop::director::GrabState::Grabbed;
            if (st == coop::director::GrabState::Failed) {
                End(Outcome::Invalid, "n8: the host's grab of the nailed box could not be made: %s", g_hostGrab->Why());
                return;
            }
        }
        Bounded(now, "n8: the host's grab of the nailed box reaching its hold stream");
        return;
    }

    // ---- n8's wall half: a box pinned to a wall the host builds ----
    case Phase::N8WallStart:
        if (!Due(now) || !FindGround(spot) || !SpawnWall(spot)) return;
        Enter(Phase::N8WallBorn);
        return;
    case Phase::N8WallBorn:
        g.wallEid = EidOf(g.wall.Get());
        if (!g.wall.Get()) {
            End(Outcome::Invalid, "n8: the wall ended before its birth was sent");
            return;
        }
        if (!g.wallEid || !HasSent(N::kBuildingStateBirth, g.wallEid)) {
            Bounded(now, "n8: the lane's birth of the wall");
            return;
        }
        if (!BoxByWall()) return;
        RestartRest();
        Enter(Phase::N8WallRest);
        return;
    case Phase::N8WallRest:
        if (Rested(now, "n8: the box by the wall at rest") && NailWall()) Enter(Phase::N8WallNailed);
        return;
    case Phase::N8WallNailed:
        if (!BirthSent()) {
            Bounded(now, "n8: the lane sent no birth of the wall's nail");
            return;
        }
        if (!Refresh() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "n8: the box at rest after the nail");
            return;
        }
        if (SayNail(kStepPinnedWall, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.wall.Get())) Enter(Phase::N8WallTold);
        return;
    case Phase::N8WallTold:
        if (!PeerSaid("bsd-n8w", 1)) {
            Bounded(now, "n8: no word of the first client judging the wall's mark");
            return;
        }
        Enter(Phase::N9Start);
        return;

    // ---- n9: the second client rejoins into forty boxes and a pair nailed in its join window ----
    case Phase::N9Start:
        if (!Due(now) || !FindGround(spot) || !SpawnPair(spot, "N9")) return;
        RestartRest();
        Enter(Phase::N9Rest);
        return;
    case Phase::N9Rest: {
        if (!Rested(now, "n9: the join-window pair at rest")) return;
        if (!FindGround(spot) || !SpawnLooseBoxes(spot)) return;
        const bool told = SayNail(kStepLife1Done, g.nail1.Get(), g.nail1Eid, g.p1[0].Get(), g.p1[1].Get());
        UE_LOGI("%s n9 staged: waiting for the rejoined client's world cut", kLog);
        if (told) Enter(Phase::N9Capture);
        return;
    }
    case Phase::N9Capture: Bounded(now, "n9: no world cut of a rejoining client"); return;
    case Phase::N9Again:  // the window's nail went to something else: a new pair is set down and nailed after the cut
        if (!Due(now) || !FindGround(spot) || !SpawnPair(spot, "N9")) return;
        RestartRest();
        Enter(Phase::N9AgainRest);
        return;
    case Phase::N9AgainRest:
        if (!Rested(now, "n9: the join-window pair at rest")) return;
        switch (NailPair("N9")) {
        case Nailed::Yes: Enter(Phase::N9Nailed); break;
        case Nailed::Again: Enter(Phase::N9Again); break;
        case Nailed::Ended: break;
        }
        return;
    case Phase::N9Nailed:
        if (!BirthSent()) {
            Bounded(now, "n9: the lane sent no birth of the join-window nail");
            return;
        }
        Enter(Phase::N9Ready);
        return;
    case Phase::N9Ready:
        if (!SlotReady(session, g.captureSlot)) {
            Bounded(now, "n9: the rejoining client was never ready");
            return;
        }
        // The first pair, broken since n4, then the pair nailed in the window: the rejoined client judges them in this order.
        if (SayNail(kStepJoinFirst, g.nail1.Get(), g.nail1Eid, g.p1[0].Get(), g.p1[1].Get()) &&
            SayNail(kStepJoinNew, g.nail.Get(), g.nailEid, g.box[0].ref.Get(), g.box[1].ref.Get()))
            Enter(Phase::N9Told);
        return;
    case Phase::N9Told:
        if (PeerSaid("bsd-n9", g.captureSlot)) {
            End(Outcome::Pass, "the host's nails are born, linked to their two mirrors, followed through a host's and a client's "
                               "carry, changed, ended and joined once, and a client's own nail body changes none");
            return;
        }
        Bounded(now, "n9: no word of the rejoined client judging the marks");
        return;
    }
}

void HostNoteCaptured(int slot) {
    if (g_phase != Phase::N9Capture) return;  // the cuts of the first joins are not the rejoin's
    const Nailed done = NailPair("N9");
    if (done == Nailed::Ended) return;
    g.captureSlot = slot;
    UE_LOGI("%s n9 %s after slot %d's world cut", kLog, done == Nailed::Yes ? "nailed the pair" : "refused the pair's spot", slot);
    Enter(done == Nailed::Yes ? Phase::N9Nailed : Phase::N9Again);
}

}  // namespace coop::dev::building_state_drill::detail::nail
