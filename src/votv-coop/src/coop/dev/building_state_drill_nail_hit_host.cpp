// coop/dev/building_state_drill_nail_hit_host.cpp -- the nail hit arms' host half (nail_hit, _wall, _off, _single, _far, _air): the
// nail steps' own geometry (a box pair nailed, a box nailed to a wall's face, or a single nail on one box), the plan the client
// walks and aims by, and the host's reading of what a client's swing at the nail does. The swing and the plan are the hit arms'
// (building_state_drill_hit_host.cpp and _hit_client.cpp); a served swing's end is judged as n6's is
// (building_state_drill_nail_client.cpp). See coop/dev/building_state_drill.h.

#include "building_state_drill_nail_host.h"

#include "build_state_probe_detail.h"  // PutHeldNail: the single nail of nail_hit_single

#include "coop/building/building_nail.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::building_state_drill::detail::nail {
namespace {

namespace BP = coop::dev::build_state_probe::detail;
namespace CJ = coop::dev::constraint_join_drill::detail;
namespace DG = coop::dev::drill_ground;
namespace PS = harness::autotest::peer_signal;
namespace BS = coop::building_state;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;
using ue_wrap::FVector;
using namespace host;

constexpr float kStandCm = 80.f;   // the client stands this far out from the nail's head, along the nail's axis
constexpr float kBehindTipCm = 30.f;   // nail_hit_single: the line behind the nail's tip, along its axis, that must meet nothing
constexpr const wchar_t* kCrowbar = L"crowbar";

enum class Phase : uint8_t {
    WaitClient, MoveHost,
    PairStart, PairRest,
    SingleStart, SingleRest,
    WallStart, WallBorn, WallRest,
    Nailed, Linked, PlanTold, Swinging, Dropped, GoneTold
};

Phase g_phase = Phase::WaitClient;
float g_floorZ = 0.f;   // the floor the geometry stands on, as FindGround returned it

void Enter(Phase p) {
    g_phase = p;
    g.phaseMs = coop::net::NowMs();
    ForgetSends();
}

const char* ArmName() {
    switch (CurrentArm()) {
    case Arm::NailHitWall: return "nail_hit_wall";
    case Arm::NailHitOff: return "nail_hit_off";
    case Arm::NailHitSingle: return "nail_hit_single";
    case Arm::NailHitFar: return "nail_hit_far";
    case Arm::NailHitAir: return "nail_hit_air";
    default: return "nail_hit";
    }
}

// nail_hit_single: a nail with no B end that is struck re-traces for one past its tip, and ends only when it finds none. The line
// from the tip, along the axis, kBehindTipCm on, must meet nothing (the nail itself apart). False says INVALID.
bool NothingBehindTip(void* nl, const FVector& a, const FVector& b) {
    void* const me = coop::players::Registry::Get().Local();
    const float dx = b.X - a.X, dy = b.Y - a.Y, dz = b.Z - a.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!me || !(len > 1.f)) {
        End(Outcome::Invalid, "%s: the nail's segment has no length (%.1f cm) or the host's player is unread", ArmName(),
            static_cast<double>(len));
        return false;
    }
    const float k = kBehindTipCm / len;
    const FVector end{b.X + dx * k, b.Y + dy * k, b.Z + dz * k};
    void* const ignore[] = {nl};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitChannel(me, b, end, kVisibilityChannel, ignore, 1, &hit)) {
        End(Outcome::Invalid, "%s: the host could not trace behind the nail's tip", ArmName());
        return false;
    }
    if (!hit.blocked) return true;
    const std::wstring who = hit.actor && R::IsLive(hit.actor) ? R::ClassNameOf(hit.actor) : std::wstring(L"an unreadable actor");
    const float px = hit.point.X - b.X, py = hit.point.Y - b.Y, pz = hit.point.Z - b.Z;
    End(Outcome::Invalid, "%s: %ls lies %.0f cm behind the nail's tip on its axis, so the host's re-trace would pair the nail",
        ArmName(), who.c_str(), static_cast<double>(std::sqrt(px * px + py * py + pz * pz)));
    return false;
}

// The plan: the nail's own location is the point struck, and the client stands kStandCm out from it along the nail's axis on its
// head side (the nail's A end, where it was driven in), at the height of a player standing on the floor. Told to the client with
// the nail's element id; the host's judge of its intents is pointed at that id. False says INVALID.
bool TellPlanOfNail() {
    void* const nl = g.nail.Get();
    void* const me = coop::players::Registry::Get().Local();
    FVector a{}, b{}, at{};
    if (!nl || !me || !SegmentOf(nl, a, b) || !E::TryGetActorLocation(nl, at)) {
        End(Outcome::Invalid, "%s: the nail's segment or location could not be read for the plan", ArmName());
        return false;
    }
    const float dx = b.X - a.X, dy = b.Y - a.Y;
    const float flat = std::sqrt(dx * dx + dy * dy);
    const float half = E::GetActorCharacterHalfHeight(me);
    if (!(flat > 1.f) || !(half > 1.f)) {
        End(Outcome::Invalid, "%s: the nail's axis has no flat run (%.1f cm) or the player's half height is unread (%.1f)", ArmName(),
            static_cast<double>(flat), static_cast<double>(half));
        return false;
    }
    if (CurrentArm() == Arm::NailHitSingle && !NothingBehindTip(nl, a, b)) return false;
    const FVector stand{at.X - dx / flat * kStandCm, at.Y - dy / flat * kStandCm, g_floorZ + half};
    UE_LOGI("%s %s plan: the nail at (%.1f,%.1f,%.1f), its axis (%.2f,%.2f) head to tip; the client stands at (%.1f,%.1f,%.1f), %.0f cm "
            "out on the head side", kLog, ArmName(), static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z),
            static_cast<double>(dx / flat), static_cast<double>(dy / flat), static_cast<double>(stand.X), static_cast<double>(stand.Y),
            static_cast<double>(stand.Z), static_cast<double>(kStandCm));
    hit::WatchTarget(g.nailEid);
    hit::TellPlan(g.nailEid, stand, at);
    return true;
}

// The served swing's outcome on the host's nail. Still standing is the nail's own re-pairing (INVALID, not a defect). Gone is not
// yet settled: the actor's end reaches the lane at the death seam's next drain, which sends the destroy and then retires the
// nail's building row, so a nail whose row stands is waited on. Row gone and no destroy sent is the lane's defect (FAIL).
enum class Ended { Yes, Wait, Said };

Ended NailEnded() {
    void* const nl = g.nail.Get();
    if (nl) {
        BS::NailSuffix ends;
        const bool read = coop::building_nail::SuffixOf(nl, ends);
        End(Outcome::Invalid, "%s: the host served the swing and the nail stands: its re-trace found a second end (ends %u,%u)",
            ArmName(), read ? ends.eidA : 0u, read ? ends.eidB : 0u);
        return Ended::Said;
    }
    if (HasSent(N::kBuildingStateDestroy, g.nailEid)) return Ended::Yes;
    if (coop::element::BuildingMirrors().Get(g.nailEid)) return Ended::Wait;
    End(Outcome::Fail, "%s: the host served a client's swing at the nail, the nail is gone and the lane sent no destroy of it",
        ArmName());
    return Ended::Said;
}

// Level open ground at the host, found at most every kPollMs. False while it waits, which `what` bounds, and when INVALID is
// said (FindGround says it when no spot qualifies; a host whose location is unread says nothing, and the bound ends that wait).
bool Ground(uint64_t now, FVector& spot, const char* what) {
    if (Due(now) && FindGround(spot)) return true;
    Bounded(now, what);
    return false;
}

}  // namespace

void HitHostTick(N::Session& session) {
    const uint64_t now = coop::net::NowMs();
    if (g.phaseMs == 0) g.phaseMs = now;
    // ONE client: the plan's mark is shared, so a second client would walk and swing too, and the judge's observer counts the
    // intents of the nail's eid from every slot.
    if (session.IsSlotWorldReady(2)) {
        End(Outcome::Invalid, "%s runs with ONE client, and a second one is in the world", ArmName());
        return;
    }
    const bool wall = CurrentArm() == Arm::NailHitWall;
    const bool single = CurrentArm() == Arm::NailHitSingle;
    FVector spot{};
    switch (g_phase) {
    case Phase::WaitClient:
        if (!SlotReady(session, 1) || !PeerSaid("bsd-ready", 1)) {
            Bounded(now, "no word that the client's replay settled");
            return;
        }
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
        Enter(Phase::MoveHost);
        return;

    // A fresh game stands the host on the KPP gate's booth: it walks to the base bed first, as n1 does, for open ground.
    case Phase::MoveHost:
        if (!g.bedWalk) {
            g.bedWalk = StartBedWalk("the host");  // null: INVALID said
            return;
        }
        switch (BedWalkState(*g.bedWalk, "the host")) {
        case 0: Bounded(now, "nail_hit: the host's walk to the base bed anchor"); return;
        case 1: break;
        default: return;  // INVALID said
        }
        Enter(wall ? Phase::WallStart : single ? Phase::SingleStart : Phase::PairStart);
        return;

    // ---- nail_hit, _off, _far, _air: the box pair of n1, nailed ----
    case Phase::PairStart:
        if (!Ground(now, spot, "nail_hit: open ground for the box pair") || !SpawnPair(spot, "NH")) return;  // SpawnPair says INVALID
        g_floorZ = spot.Z;
        RestartRest();
        Enter(Phase::PairRest);
        return;
    case Phase::PairRest:
        if (!Rested(now, "nail_hit: the pair at rest")) return;
        switch (NailPair("NH")) {
        case Nailed::Yes: Enter(Phase::Nailed); break;
        case Nailed::Again: Enter(Phase::PairStart); break;
        case Nailed::Ended: break;
        }
        return;

    // ---- nail_hit_single: n7's single nail on one box, as the held verb sets it (no carry, no second box) ----
    case Phase::SingleStart: {
        void* nl = nullptr;
        void* box = nullptr;
        if (!Ground(now, spot, "nail_hit_single: open ground for the box")) return;
        // No carry follows, so n7's shift east is not taken: the box stands at the level footprint's centre.
        UE_LOGI("%s nail_hit_single starts at (%.1f,%.1f,%.1f): the level footprint's centre", kLog, static_cast<double>(spot.X),
                static_cast<double>(spot.Y), static_cast<double>(spot.Z));
        if (!BP::PutHeldNail("nail_hit_single", "NH", g.nailCls, g.boxCls, {spot.X, spot.Y, spot.Z + kLiftCm}, nl, box, kHeldNailCm) ||
            !nl || !box) {
            End(Outcome::Invalid, "nail_hit_single: the single box and its nail did not stand");
            return;
        }
        g_floorZ = spot.Z;
        SetBoxes(box, nullptr);
        g.nail.Set(nl);
        g.nailEid = 0;
        RestartRest();
        Enter(Phase::SingleRest);
        return;
    }
    // The nail is born while the box settles, and Enter forgets the sends: the birth is read here, and Nailed does not ask again.
    case Phase::SingleRest:
        if (!BirthSent()) {
            Bounded(now, "nail_hit_single: the lane's birth of the single nail");
            return;
        }
        if (Rested(now, "nail_hit_single: the box at rest")) Enter(Phase::Nailed);
        return;

    // ---- nail_hit_wall: n8's box nailed to the face of a wall the host builds ----
    case Phase::WallStart:
        if (!Ground(now, spot, "nail_hit_wall: open ground for the wall") || !SpawnWall(spot)) return;  // SpawnWall says INVALID
        g_floorZ = spot.Z;
        Enter(Phase::WallBorn);
        return;
    case Phase::WallBorn:
        g.wallEid = EidOf(g.wall.Get());
        if (!g.wall.Get()) {
            End(Outcome::Invalid, "nail_hit_wall: the wall ended before its birth was sent");
            return;
        }
        if (!g.wallEid || !HasSent(N::kBuildingStateBirth, g.wallEid)) {
            Bounded(now, "nail_hit_wall: the lane's birth of the wall");
            return;
        }
        if (!BoxByWall()) return;
        RestartRest();
        Enter(Phase::WallRest);
        return;
    case Phase::WallRest:
        if (Rested(now, "nail_hit_wall: the box by the wall at rest") && NailWall()) Enter(Phase::Nailed);
        return;

    // ---- both: the nail stands; the client's copy links (n6's setup mark); then the plan ----
    case Phase::Nailed:
        if (!single && !BirthSent()) {
            Bounded(now, "nail_hit: the lane sent no birth of the nail");
            return;
        }
        if (!Refresh() || !AllStable(kQuietTicks) || !AllClosed()) {
            Bounded(now, "nail_hit: the boxes at rest after the nail");
            return;
        }
        // The nail's other end: the wall, the pair's second box, or none for the single nail.
        if (SayNail(kStepPair2, g.nail.Get(), g.nailEid, g.box[0].ref.Get(),
                    wall ? g.wall.Get() : single ? nullptr : g.box[1].ref.Get()))
            Enter(Phase::Linked);
        return;
    case Phase::Linked:
        if (!PeerSaid("bsd-n6a", 1)) {
            Bounded(now, "nail_hit: no word of the client's copy of the nail linking");
            return;
        }
        if (TellPlanOfNail()) Enter(Phase::PlanTold);
        return;

    // ---- the swings: the client takes the crowbar once its own line meets the nail's copy; the host reads each intent ----
    case Phase::PlanTold: {
        if (coop::hand_item::HeldItem(1) != kCrowbar) {
            Bounded(now, "nail_hit: the crowbar never showed in the client's hand");
            return;
        }
        if (!g.nail.Get() || !E::TryGetActorLocation(g.nail.Get(), g.spot)) {
            End(Outcome::Invalid, "%s: the nail's location could not be read before the swings", ArmName());
            return;
        }
        // Armed before the swing, which ends the nail at a tick of the client's choosing: the drop's spawn is then on record.
        coop::host_spawn_watcher::dev::ArmSpawnRecord(true);
        PS::Mark("bsd-crowbar-1");
        UE_LOGI("%s %s: the host saw the crowbar in slot 1's hand", kLog, ArmName());
        Enter(Phase::Swinging);
        return;
    }
    case Phase::Swinging: {
        // nail_hit_far and nail_hit_air: the judge's first word on the nail's intent that is no timing one is the verdict.
        if (IsForgeArm()) {
            if (hit::JudgeForge()) return;
            char text[200];
            std::snprintf(text, sizeof(text), "%s: the host judged no swing of the client's that decides the forged claim (%s)",
                          ArmName(), hit::JudgedText().c_str());
            Bounded(now, text);
            return;
        }
        // The first refusal that is no timing one is what this arm measures: said at once, with the judge's counts.
        if (const char* bad = hit::BadReason()) {
            End(Outcome::Invalid, "%s: the host refused a client's swing at the nail: '%s' (%s); for 'not on target' the first blocker "
                                  "is the 'piece swing' line of hit_judge above", ArmName(), bad, hit::JudgedText().c_str());
            return;
        }
        if (!hit::ServedSeen()) {
            char text[200];
            std::snprintf(text, sizeof(text), "nail_hit: the host served no swing of the client's (%s)", hit::JudgedText().c_str());
            Bounded(now, text);
            return;
        }
        switch (NailEnded()) {
        case Ended::Said: return;
        case Ended::Wait: Bounded(now, "nail_hit: the lane's destroy of the served nail"); return;
        case Ended::Yes: break;
        }
        hit::TellJudged(g.nailEid, "served");
        Enter(Phase::Dropped);
        return;
    }
    case Phase::Dropped: {
        // n6's instruments: the drop is found where the nail stood and its PropSpawn proven sent (the record armed before the swing).
        if (!Due(now)) {
            Bounded(now, "nail_hit: the host's drop");
            return;
        }
        void* const drop = DG::NearestOf(kDropClass, g.spot, kDropWithinCm);
        const uint32_t dropEid = drop ? EidOf(drop) : 0u;
        if (!dropEid || !coop::host_spawn_watcher::dev::SpawnSent(dropEid)) {
            Bounded(now, "nail_hit: the host's drop and its spawn going out");
            return;
        }
        coop::host_spawn_watcher::dev::ArmSpawnRecord(false);
        if (SayNail(kStepEndGone, nullptr, g.nailEid, g.box[0].ref.Get(), drop, dropEid)) Enter(Phase::GoneTold);
        return;
    }
    case Phase::GoneTold:
        if (PeerSaid("bsd-n6", 1)) {
            End(Outcome::Pass, "%s: a client's swing at the host's nail reached the host as a hit, the nail ended and its destroy was "
                               "sent, the client's copy is gone, and it made no drop of its own beside the host's", ArmName());
            return;
        }
        Bounded(now, "nail_hit: no word of the client judging the nail's end");
        return;
    }
}

}  // namespace coop::dev::building_state_drill::detail::nail
