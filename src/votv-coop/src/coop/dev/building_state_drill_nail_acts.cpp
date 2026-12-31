// coop/dev/building_state_drill_nail_acts.cpp -- the acts the nail steps' host is made of: the boxes it spawns and watches at
// rest, the nail it puts in, the carries, and the nail mark that follows each; the order of the steps is
// building_state_drill_nail_host.cpp. See coop/dev/building_state_drill.h.

#include "building_state_drill_nail_host.h"

#include "build_state_probe_detail.h"  // the probe's spawn, nail and read helpers: one copy of each

#include "coop/building/building_birth.h"
#include "coop/building/building_nail.h"
#include "coop/dev/director/director.h"
#include "coop/dev/nail_act.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/props/prop_drive_host.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace coop::dev::building_state_drill::detail::nail::host {
namespace {

namespace BP = coop::dev::build_state_probe::detail;
namespace CJ = coop::dev::constraint_join_drill::detail;
namespace DG = coop::dev::drill_ground;
namespace NA = coop::dev::nail_act;
namespace PD = coop::prop_drive_host;
namespace E  = ue_wrap::engine;
namespace NL = ue_wrap::nail;
namespace BS = coop::building_state;
namespace DR = coop::director;
namespace SS = coop::shelter_spot;
namespace BB = coop::building_birth;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;
using ue_wrap::FVector;

constexpr const wchar_t* kBrokenBody =
    L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature";
constexpr float    kFootCm = 250.f;         // the open footprint kept clear round a pair, the carry's path included
constexpr float    kCrowdCm = 400.f;        // another box within this of a spot turns it away
constexpr float    kHammerDamage = 100.f;
constexpr float    kDownTailCm = 30.f;      // the straight-down nail reaches this far past the box's foot
constexpr float    kDropAboveCm = 60.f;     // the pinned box starts this far above the Landscape point
constexpr float    kReachDownCm = 2500.f;
constexpr float    kLooseStepCm = 130.f;
constexpr float    kWallYawDeg = 90.f;      // n8's wall: turned a quarter, so its faces look along -X and +X and its bounds are exact
constexpr float    kBoxGapCm = 5.f;         // the box is spawned this far from the wall's face, to rest against it
constexpr float    kBoxHalfGuessCm = 30.f;  // a guess at the box's half width: only where it first stands (the nail reads its bounds at rest)
constexpr float    kWallTailCm = 5.f;       // the nail reaches this far past the wall's face
constexpr float    kFaceMaxCm = 60.f;       // the box's centre rests this near the wall's face, at most
constexpr float    kTipFloorUpCm = 50.f;    // n7's second placement: the floor under the tip is traced from this far above it
constexpr float    kTipFloorDownCm = 400.f; // ... to this far below it
constexpr float    kPi = 3.14159265f;
constexpr int      kLooseBoxes = 40;
constexpr int      kLooseCols = 8;
constexpr int      kLandTries = 12;
constexpr float    kBedReachCm = 150.f;     // a walk to the bed anchor ends this near it (the stage's own landing bound)
constexpr int      kBedWalkS = 300;         // the director's deadline for it: the only clock of the move
const FVector      kCarryAway{-1.f, 0.f, 0.f};  // the direction every carry of box A runs (the first client's n3 carry runs it too)

class Voice final : public NA::Voice {
public:
    void Info(const char* line) override { UE_LOGI("%s %s", kLog, line); }
    void Warn(const char* line) override { UE_LOGW("%s %s", kLog, line); }
    void Event(const char* line) override { UE_LOGI("%s %s", kLog, line); }
    void Unmeasured(const char* act, const char* line) override { End(Outcome::Invalid, "%s: %s", act, line); }
    std::string TransformOf(void* actor) override { return BP::TransformOf(actor); }
    std::string LabelOf(void* actor) override { return BP::LabelOf(actor); }
    std::string NailState(void* nail) override { return BP::NailState(nail); }
};

Voice g_voice;

void Report(char, const char* why) { End(Outcome::Invalid, "%s", why); }

}  // namespace

State g;

bool Bounded(uint64_t now, const char* what) {
    if (now - g.phaseMs < kNailBoundMs) return false;
    End(Outcome::Invalid, "%s within %llu s", what, static_cast<unsigned long long>(kNailBoundMs / 1000));
    return true;
}

bool Due(uint64_t now) {
    if (now - g.polledMs < kPollMs) return false;
    g.polledMs = now;
    return true;
}

void SetBoxes(void* a, void* b) {
    g.nb = b ? 2 : 1;
    g.box[0] = Box{};
    g.box[1] = Box{};
    g.box[0].ref.Set(a);
    if (b) g.box[1].ref.Set(b);
}

// Every box is alive and its prop element id is read. False says INVALID.
bool Refresh() {
    for (size_t i = 0; i < g.nb; ++i) {
        void* b = g.box[i].ref.Get();
        if (!b) {
            End(Outcome::Invalid, "box %c died", static_cast<char>('A' + i));
            return false;
        }
        g.box[i].eid = BP::EidOf(b);
    }
    return true;
}

bool AllBound() {
    for (size_t i = 0; i < g.nb; ++i)
        if (g.box[i].eid == 0u) return false;
    return true;
}

bool AllClosed() {
    for (size_t i = 0; i < g.nb; ++i)
        if (PD::ContextOf(g.box[i].ref.Get(), g.box[i].eid).open) return false;
    return true;
}

// Every box has stood still for `ticks` ticks (each box's own count advances every call).
bool AllStable(int ticks) {
    bool all = true;
    for (size_t i = 0; i < g.nb; ++i) {
        FVector at{};
        void* b = g.box[i].ref.Get();
        all = (E::TryGetActorLocation(b, at) && DG::Stable(g.box[i].rest, at, DG::Quiet(b), ticks)) && all;
    }
    return all;
}

void RestartRest() {
    for (size_t i = 0; i < g.nb; ++i) DG::Restart(g.box[i].rest);
}

bool AllEnded() {
    for (size_t i = 0; i < g.nb; ++i)
        if (!g.box[i].ended) return false;
    return true;
}

void ClearEnded() {
    for (size_t i = 0; i < g.nb; ++i) g.box[i].ended = false;
}

// prop_drive_host's End listener: a box's row closed with a final pose told to the clients.
void OnEnd(uint32_t eid, uint32_t) {
    if (Done()) return;
    for (size_t i = 0; i < g.nb; ++i)
        if (g.box[i].eid == eid) g.box[i].ended = true;
}

// remote_prop's release listener: the first client let go of box A (n3), so the Ends that follow are the carry's.
void OnRelease(uint32_t eid, uint8_t slot) {
    if (Done() || !g.watchRelease || g.nb == 0 || eid != g.box[0].eid || slot != 1) return;
    g.letGo = true;
    ClearEnded();
    RestartRest();
    UE_LOGI("%s box A is let go (slot 1's release reached the host)", kLog);
}

// ---- the nail and its marks ----

void PoseOf(void* actor, float (&p)[6]) {
    FVector at{};
    ue_wrap::FRotator rot{};
    if (!actor || !E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, rot)) return;
    p[0] = at.X;
    p[1] = at.Y;
    p[2] = at.Z;
    p[3] = rot.Pitch;
    p[4] = rot.Yaw;
    p[5] = rot.Roll;
}

// The mark that says the nail `nl` (null: it is gone) and the two actors `a` and `b` stand as they do now.
bool SayNail(uint8_t step, void* nl, uint32_t nailEid, void* a, void* b, uint32_t dropEid) {
    BS::NailMark m;
    m.step = step;
    m.nailEid = nailEid;
    m.dropEid = dropEid;
    if (nl) {
        const int nailed = BP::ReadBoolField(nl, L"nailed"), broken = BP::ReadBoolField(nl, L"broken");
        if (!coop::building_nail::SuffixOf(nl, m.ends) || nailed < 0 || broken < 0) {
            End(Outcome::Invalid, "the nail's state could not be read for the mark of step %u", static_cast<unsigned>(step));
            return false;
        }
        m.nailed = static_cast<uint8_t>(nailed);
        m.broken = static_cast<uint8_t>(broken);
    }
    PoseOf(a, m.poseA);
    PoseOf(b, m.poseB);
    if (BB::dev::SendNailMark(m)) return true;
    End(Outcome::Invalid, "the nail mark of step %u for eid=%u could not be sent", static_cast<unsigned>(step), nailEid);
    return false;
}

std::shared_ptr<DR::BackgroundWalk> StartBedWalk(const char* who) {
    void* me = coop::players::Registry::Get().Local();
    const SS::Target t = me ? SS::Choose(me) : SS::Target{};
    if (t.kind != SS::Kind::Bed) {
        End(Outcome::Invalid, "%s: the nail steps need the base bed anchor and shelter_spot chose %s", who, SS::KindName(t.kind));
        return nullptr;
    }
    UE_LOGI("%s %s walks to the base bed anchor (%.0f,%.0f,%.0f)", kLog, who, static_cast<double>(t.x), static_cast<double>(t.y),
            static_cast<double>(t.z));
    return DR::StartBackgroundWalk(FVector{t.x, t.y, t.z}, kBedReachCm, kBedWalkS);
}

int BedWalkState(DR::BackgroundWalk& walk, const char* who) {
    const int s = walk.state.load();
    if (s == 0) return 0;
    if (s == 1) {
        UE_LOGI("%s %s reached the base bed anchor", kLog, who);
        return 1;
    }
    End(Outcome::Invalid, "%s could not reach the base bed anchor: the director's reason is '%s'", who,
        walk.goal.failReason && walk.goal.failReason[0] ? walk.goal.failReason : "no reason given");
    return -1;
}

bool FindGround(FVector& spot, float eastCm) {
    void* host = coop::players::Registry::Get().Local();
    FVector at{};
    if (!host || !E::TryGetActorLocation(host, at)) return false;
    if (DG::FindSpot(host, at, kFootCm, CJ::kBoxClass, kCrowdCm, "BUILDING-STATE-DRILL", spot, g.refused, g.nRefused)) {
        spot.X += eastCm;
        return true;
    }
    End(Outcome::Invalid, "no level open ground with a clear footprint and no other box near");
    return false;
}

bool SpawnPair(const FVector& spot, const char* tag) {
    BP::Pair p;
    if (!BP::MakePair(g.boxCls, {spot.X, spot.Y, spot.Z + kLiftCm}, tag, p) || !p.a || !p.b) {
        End(Outcome::Invalid, "%s: the pair of boxes did not stand", tag);
        return false;
    }
    SetBoxes(p.a, p.b);
    g.pairSpot = spot;
    return true;
}

// The pair at rest with its drives closed and its element ids read. False while it settles (and when a bound ends it).
bool Rested(uint64_t now, const char* what) {
    if (!Refresh()) return false;
    if (AllBound() && AllStable(kQuietTicks) && AllClosed()) return true;
    Bounded(now, what);
    return false;
}

namespace {
// The nail's two ends are the pair's two boxes (either way round).
bool EndsArePair(void* ea, void* eb) {
    void* const a = g.box[0].ref.Get();
    void* const b = g.box[1].ref.Get();
    return a && b && ((ea == a && eb == b) || (ea == b && eb == a));
}

std::string Described(void* actor) { return BP::ClassOrNull(actor) + "/" + BP::LabelOf(actor); }

// The nail (null: none yet) and every box standing are destroyed and `spot` joins the refused ones. True while tries remain.
bool TearDownAndRefuse(const FVector& spot, void* nl) {
    g.refused[g.nRefused++] = spot;
    if (nl) E::DestroyActor(nl);
    for (size_t i = 0; i < g.nb; ++i) E::DestroyActor(g.box[i].ref.Get());
    g.nail.Reset();
    g.nailEid = 0;
    g.nb = 0;
    g.box[0] = Box{};
    g.box[1] = Box{};
    return g.nRefused < kPairTries;
}
}  // namespace

Sight CheckGrabSight(const char* tag, const FVector& spot, void* nail) {
    void* const box = g.box[0].ref.Get();
    void* const me = coop::players::Registry::Get().Local();
    FVector stand{}, mePos{}, c{}, ext{};
    const float half = me ? E::GetActorCharacterHalfHeight(me) : 0.f;
    if (!box || !me || !(half > 1.f) || !CJ::StandOf(box, kCarryAway, stand) || !E::TryGetActorLocation(me, mePos) ||
        !E::GetActorBounds(box, true, c, ext)) {
        End(Outcome::Invalid, "%s: the stand point, the eye height or box A's bounds could not be read for the grab's sight check", tag);
        return Sight::Ended;
    }
    // The eye at the stand: the floor under box A (its bounds' foot), the capsule's half height, and this player's camera
    // above its own pawn (the stand is a point on the level footprint the spot measured).
    const float eyeUp = E::GetCameraLocation().Z - mePos.Z;
    const FVector eye{stand.X, stand.Y, (c.Z - ext.Z) + half + eyeUp};
    // The held nail runs from box A's face: it is part of what is grabbed, never an obstacle to the aim.
    void* const ignore[1] = {nail};
    const uint8_t types[2] = {0, 1};  // WorldStatic, WorldDynamic: the set the player's own reach trace shares (trace.h)
    ue_wrap::trace::Hit h;
    if (!ue_wrap::trace::LineHitForObjects(me, eye, c, types, 2, ignore, nail ? 1 : 0, &h)) {
        End(Outcome::Invalid, "%s: the grab's sight trace could not run", tag);
        return Sight::Ended;
    }
    const bool seen = !h.blocked || h.actor == box;
    UE_LOGI("%s %s grab sight: stand (%.0f,%.0f,%.0f), eye z %.0f (%.0f above the floor), target box A's bounds centre (%.0f,%.0f,%.0f), "
            "the trace hit %s: %s", kLog, tag, static_cast<double>(stand.X), static_cast<double>(stand.Y), static_cast<double>(stand.Z),
            static_cast<double>(eye.Z), static_cast<double>(eye.Z - (c.Z - ext.Z)), static_cast<double>(c.X), static_cast<double>(c.Y),
            static_cast<double>(c.Z), !h.blocked ? "nothing" : (h.actor ? Described(h.actor).c_str() : "an unnamed actor"),
            seen ? "box A is in sight" : "the spot is refused");
    if (seen) return Sight::Clear;
    if (TearDownAndRefuse(spot, nail)) return Sight::Again;
    End(Outcome::Invalid, "%s: the grab could not see box A from the carry's stand point at any of the %d spots tried", tag, kPairTries);
    return Sight::Ended;
}

Nailed NailPair(const char* tag) {
    void* nl = nullptr;
    if (!NA::NailThePair(g_voice, tag, tag, g.nailCls, g.box[0].ref.Get(), g.box[1].ref.Get(), nl)) return Nailed::Ended;
    void *ea = nullptr, *eb = nullptr;
    NL::EndActors(nl, ea, eb);
    if (!EndsArePair(ea, eb)) {
        UE_LOGI("%s %s: the nail's ends are %s and %s, not the pair %s and %s: the nail and the pair are destroyed and the spot "
                "(%.0f,%.0f,%.0f) is refused (try %d of %d)", kLog, tag, Described(ea).c_str(), Described(eb).c_str(),
                Described(g.box[0].ref.Get()).c_str(), Described(g.box[1].ref.Get()).c_str(), static_cast<double>(g.pairSpot.X),
                static_cast<double>(g.pairSpot.Y), static_cast<double>(g.pairSpot.Z), g.nRefused + 1, kPairTries);
        if (TearDownAndRefuse(g.pairSpot, nl)) return Nailed::Again;
        End(Outcome::Invalid, "%s: the nail ended on something other than the pair at all %d spots tried", tag, kPairTries);
        return Nailed::Ended;
    }
    g.nRefused = 0;
    g.nail.Set(nl);
    g.nailEid = 0;
    RestartRest();
    return Nailed::Yes;
}

// The death seam's handler for building pieces: the host's nail ending is the first event n6's mark waits on.
void OnNailEnd(const coop::element::death_seam::Death& death) {
    if (!death.mirror && !death.streamedOut && g.nailEid != 0 && death.eid == g.nailEid) g.nailDead = true;
}

// The nail's element id is read and its birth has been sent.
bool BirthSent() {
    g.nailEid = EidOf(g.nail.Get());
    return g.nailEid != 0 && HasSent(N::kBuildingStateBirth, g.nailEid);
}

void BeginCarry(float cm) {
    g.carry.Begin(g.box[0].ref.Get(), kCarryAway, 'H', cm, &Report);
    g.carryDone = false;
}

// The carry has ended and every box's row has closed after the let-go and the set rests: true when the mark may go.
bool CarryRested(uint64_t now, const char* what) {
    if (!Refresh()) return false;
    if (!g.carryDone) {
        const CJ::CarryAct::Status st = g.carry.Tick();
        if (st == CJ::CarryAct::Status::Failed) return false;
        if (st == CJ::CarryAct::Status::Working) {
            Bounded(now, "the carry");
            return false;
        }
        g.carryDone = true;
        ClearEnded();
        RestartRest();
    }
    if (AllEnded() && AllStable(kQuietTicks) && AllClosed()) return true;
    Bounded(now, what);
    return false;
}

// n4: the nail's own body for a broken constraint, as the engine's delegate calls it.
bool RunBrokenBody(void* nl) {
    void* fn = BP::FnOf(nl, kBrokenBody);
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<int32_t>(L"ConstraintIndex", 0) && ue_wrap::Call(nl, f);
}

bool CallDamage(void* nl) {
    void* fn = BP::FnOf(nl, L"addDamage");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<float>(L"damage", kHammerDamage) && ue_wrap::Call(nl, f);
}

// n7: where the nail's segment runs, from its own n().
bool SegmentOf(void* nl, FVector& a, FVector& b) {
    void* fn = BP::FnOf(nl, L"n");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(nl, f)) return false;
    a = f.Get<FVector>(L"A");
    b = f.Get<FVector>(L"B");
    return true;
}

// n7: the second box, centred kBox2PastTipCm past the nail's tip along its segment as it runs now (after the carry), so the
// hammer's re-trace along that segment strikes it.
bool PlaceSecondBox() {
    void* nl = g.nail.Get();
    FVector a{}, b{};
    if (!nl || !SegmentOf(nl, a, b)) {
        End(Outcome::Invalid, "n7: the nail's segment could not be read");
        return false;
    }
    const float len = std::sqrt((b.X - a.X) * (b.X - a.X) + (b.Y - a.Y) * (b.Y - a.Y) + (b.Z - a.Z) * (b.Z - a.Z));
    if (!(len > 1.f)) {
        End(Outcome::Invalid, "n7: the nail's segment has no length");
        return false;
    }
    const FVector at{b.X + (b.X - a.X) / len * kBox2PastTipCm, b.Y + (b.Y - a.Y) / len * kBox2PastTipCm,
                     b.Z + (b.Z - a.Z) / len * kBox2PastTipCm};
    UE_LOGI("%s n7 segment from (%.1f,%.1f,%.1f) to (%.1f,%.1f,%.1f), %.1f cm long: the second box is set at (%.1f,%.1f,%.1f)", kLog,
            static_cast<double>(a.X), static_cast<double>(a.Y), static_cast<double>(a.Z), static_cast<double>(b.X),
            static_cast<double>(b.Y), static_cast<double>(b.Z), static_cast<double>(len), static_cast<double>(at.X),
            static_cast<double>(at.Y), static_cast<double>(at.Z));
    void* second = E::SpawnActor(g.boxCls, at);
    if (!second) {
        End(Outcome::Invalid, "n7: the second box did not stand on the nail's line");
        return false;
    }
    g.box[1] = Box{};
    g.box[1].ref.Set(second);
    g.nb = 2;
    g.box2Replaced = false;
    RestartRest();
    return true;
}

namespace {
// True when the segment a..b passes through the axis-aligned box (centre c, half extents e): the slab test on t in [0, 1].
bool SegmentThroughBox(const FVector& a, const FVector& b, const FVector& c, const FVector& e) {
    const float p[3] = {a.X, a.Y, a.Z}, d[3] = {b.X - a.X, b.Y - a.Y, b.Z - a.Z};
    const float lo[3] = {c.X - e.X, c.Y - e.Y, c.Z - e.Z}, hi[3] = {c.X + e.X, c.Y + e.Y, c.Z + e.Z};
    float t0 = 0.f, t1 = 1.f;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            if (p[i] < lo[i] || p[i] > hi[i]) return false;
            continue;
        }
        float ta = (lo[i] - p[i]) / d[i], tb = (hi[i] - p[i]) / d[i];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::fmax(t0, ta);
        t1 = std::fmin(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}
}  // namespace

// n7: box 2 has rested. The hammer's re-trace is the line n() gives (A to B, `length` long, the nail's own reach), so box 2's
// bounds must meet it. A miss sets box 2 again once, on the floor under the tip; a second miss is INVALID with its numbers.
Line CheckBox2Line() {
    void* nl = g.nail.Get();
    void* second = g.box[1].ref.Get();
    FVector a{}, b{}, c{}, ext{};
    if (!nl || !second || !SegmentOf(nl, a, b) || !E::GetActorBounds(second, true, c, ext)) {
        End(Outcome::Invalid, "n7: the nail's segment or box 2's bounds could not be read for the line check");
        return Line::Ended;
    }
    const bool on = SegmentThroughBox(a, b, c, ext);
    const double top = static_cast<double>(c.Z + ext.Z), lineZ = static_cast<double>((a.Z + b.Z) * 0.5f);
    UE_LOGI("%s n7 line check (%s%s): segment (%.1f,%.1f,%.1f) to (%.1f,%.1f,%.1f), box 2 centre (%.1f,%.1f,%.1f) half "
            "(%.1f,%.1f,%.1f), top z=%.1f, line z=%.1f", kLog, on ? "on the line" : "off the line",
            g.box2Replaced ? ", after the second placement" : "", static_cast<double>(a.X), static_cast<double>(a.Y),
            static_cast<double>(a.Z), static_cast<double>(b.X), static_cast<double>(b.Y), static_cast<double>(b.Z),
            static_cast<double>(c.X), static_cast<double>(c.Y), static_cast<double>(c.Z), static_cast<double>(ext.X),
            static_cast<double>(ext.Y), static_cast<double>(ext.Z), top, lineZ);
    if (on) return Line::On;
    if (g.box2Replaced) {
        End(Outcome::Invalid, "n7: box 2 settled off the nail's line (top z=%.1f, line z=%.1f)", top, lineZ);
        return Line::Ended;
    }
    // The tip's ground: the floor straight under the tip's point, so box 2 starts resting on it, a centre's height up.
    const float len = std::sqrt((b.X - a.X) * (b.X - a.X) + (b.Y - a.Y) * (b.Y - a.Y) + (b.Z - a.Z) * (b.Z - a.Z));
    const FVector tip{b.X + (b.X - a.X) / len * kBox2PastTipCm, b.Y + (b.Y - a.Y) / len * kBox2PastTipCm,
                      b.Z + (b.Z - a.Z) / len * kBox2PastTipCm};
    void* host = coop::players::Registry::Get().Local();
    ue_wrap::trace::Hit h;
    if (!(len > 1.f) || !host ||
        !ue_wrap::trace::LineHitStatDyn(host, {tip.X, tip.Y, tip.Z + kTipFloorUpCm}, {tip.X, tip.Y, tip.Z - kTipFloorDownCm}, &h) ||
        !h.blocked) {
        End(Outcome::Invalid, "n7: box 2 settled off the nail's line (top z=%.1f, line z=%.1f) and no floor was found under the tip",
            top, lineZ);
        return Line::Ended;
    }
    const FVector again{tip.X, tip.Y, h.point.Z + ext.Z + 1.f};
    UE_LOGI("%s n7 box 2 is set again on the tip's floor (z=%.1f): at (%.1f,%.1f,%.1f)", kLog, static_cast<double>(h.point.Z),
            static_cast<double>(again.X), static_cast<double>(again.Y), static_cast<double>(again.Z));
    E::DestroyActor(second);
    void* fresh = E::SpawnActor(g.boxCls, again);
    if (!fresh) {
        End(Outcome::Invalid, "n7: box 2 did not stand again on the tip's floor");
        return Line::Ended;
    }
    g.box[1] = Box{};
    g.box[1].ref.Set(fresh);
    g.box2Replaced = true;
    RestartRest();
    return Line::Replaced;
}

// n8: one lane tried a call, over open ground whose first hit straight down is the Landscape: the box starts above it.
bool FindLandscape(FVector& at) {
    void* host = coop::players::Registry::Get().Local();
    FVector me{}, spot{};
    if (!host || !E::TryGetActorLocation(host, me)) return false;
    if (g.landTry >= kLandTries) {
        End(Outcome::Invalid, "n8: no open ground near the host has the Landscape as its first hit straight down");
        return false;
    }
    const float ang = static_cast<float>(g.landTry) * 0.5236f;
    const float ring = 600.f + 150.f * static_cast<float>(g.landTry++);
    const FVector around{me.X + std::cos(ang) * ring, me.Y + std::sin(ang) * ring, me.Z};
    if (!DG::FindSpot(host, around, 100.f, CJ::kBoxClass, kCrowdCm, "BUILDING-STATE-DRILL", spot)) return false;
    ue_wrap::trace::Hit h;
    const FVector air{spot.X, spot.Y, spot.Z + 300.f};
    if (!ue_wrap::trace::LineHitStatDyn(host, air, {air.X, air.Y, air.Z - kReachDownCm}, &h) || !h.blocked || !h.actor) return false;
    if (BP::ClassOrNull(h.actor).find("Landscape") == std::string::npos) return false;
    at = {air.X, air.Y, h.point.Z + kDropAboveCm};
    return true;
}

// n8: the nail straight down through the box into the ground, by the projectile verb.
bool NailDown() {
    void* box = g.box[0].ref.Get();
    FVector c{}, ext{};
    if (!E::GetActorBounds(box, true, c, ext) || !(ext.Z > 1.f)) {
        End(Outcome::Invalid, "n8: the box's bounds could not be read");
        return false;
    }
    void* nl = BP::SpawnNail(g.nailCls, "N8", {c.X, c.Y, c.Z + ext.Z + 1.f}, 1.f + 2.f * ext.Z + kDownTailCm,
                             ue_wrap::FRotator{-90.f, 0.f, 0.f});
    bool fail = false;
    if (!nl || !BP::CallVerb(nl, L"nailNail", fail) || BP::ReadBoolField(nl, L"nailed") != 1) {
        End(Outcome::Invalid, "n8: the nail did not pin the box to the ground (spawned=%d fail=%d)", nl ? 1 : 0, fail ? 1 : 0);
        return false;
    }
    UE_LOGI("%s n8: the nail is driven into the ground: static=%d nailed=%d", kLog, BP::ReadBoolField(nl, L"static"),
            BP::ReadBoolField(nl, L"nailed"));
    g.nail.Set(nl);
    RestartRest();
    return true;
}

// ---- n8's wall half ----

namespace {
// The wall's face normal: its local +Y (the thin side, scale 0.2) turned by the wall's yaw.
FVector WallNormal() {
    const float rad = kWallYawDeg * kPi / 180.f;
    return {-std::sin(rad), std::cos(rad), 0.f};
}

// An axis-aligned box's half extent along the horizontal direction `n` (the wall stands at a right angle, so its bounds are exact).
float HalfAlong(const FVector& ext, const FVector& n) { return std::fabs(n.X) * ext.X + std::fabs(n.Y) * ext.Y; }
}  // namespace

bool SpawnWall(const FVector& spot) {
    void* const wall = MakeWallAt(spot, kWallYawDeg, kDrillWallScale);
    if (!wall) {
        End(Outcome::Invalid, "n8: the host could not build a wall to nail a box to");
        return false;
    }
    g.wall.Set(wall);
    g.wallEid = 0;
    g.spot = spot;
    return true;
}

bool BoxByWall() {
    void* const wall = g.wall.Get();
    FVector c{}, ext{};
    if (!wall || !E::GetActorBounds(wall, true, c, ext) || !(ext.X > 1.f)) {
        End(Outcome::Invalid, "n8: the wall's bounds could not be read");
        return false;
    }
    const FVector n = WallNormal();
    const float out = HalfAlong(ext, n) + kBoxGapCm + kBoxHalfGuessCm;
    void* const box = E::SpawnActor(g.boxCls, {c.X + n.X * out, c.Y + n.Y * out, g.spot.Z + kLiftCm});
    if (!box) {
        End(Outcome::Invalid, "n8: the box did not stand by the wall");
        return false;
    }
    SetBoxes(box, nullptr);
    return true;
}

bool NailWall() {
    void* const box = g.box[0].ref.Get();
    void* const wall = g.wall.Get();
    FVector cb{}, eb{}, cw{}, ew{};
    if (!box || !wall || !E::GetActorBounds(box, true, cb, eb) || !E::GetActorBounds(wall, true, cw, ew)) {
        End(Outcome::Invalid, "n8: the box's or the wall's bounds could not be read");
        return false;
    }
    const FVector n = WallNormal();
    const float halfT = HalfAlong(ew, n);
    const float extN = HalfAlong(eb, n);
    const float toFace = (cb.X - cw.X) * n.X + (cb.Y - cw.Y) * n.Y - halfT;  // the box's centre, from the wall's face
    if (toFace < 0.f || toFace > kFaceMaxCm || std::fabs(cb.Z - cw.Z) > ew.Z) {
        End(Outcome::Invalid, "n8: the box does not rest against the wall's face (centre %.1f cm from it, %.1f cm off the wall's middle height)",
            static_cast<double>(toFace), static_cast<double>(cb.Z - cw.Z));
        return false;
    }
    // The nail starts outside the box's far face and runs along -n through the box (trace 1) into the wall (trace 2).
    const FVector start{cb.X + n.X * (extN + 1.f), cb.Y + n.Y * (extN + 1.f), cb.Z};
    const float length = extN + 1.f + toFace + kWallTailCm;
    const float yaw = std::atan2(-n.Y, -n.X) * 180.f / kPi;
    void* const nl = BP::SpawnNail(g.nailCls, "N8W", start, length, ue_wrap::FRotator{0.f, yaw, 0.f});
    bool fail = false;
    if (!nl || !BP::CallVerb(nl, L"nailNail", fail) || BP::ReadBoolField(nl, L"nailed") != 1) {
        End(Outcome::Invalid, "n8: the nail did not pin the box to the wall (spawned=%d fail=%d)", nl ? 1 : 0, fail ? 1 : 0);
        return false;
    }
    BS::NailSuffix ends;
    if (!coop::building_nail::SuffixOf(nl, ends) || ends.eidA == 0 || ends.eidB != g.wallEid) {
        End(Outcome::Invalid, "n8: the nail's ends (eid %u, %u) are not the box and the wall (eid %u)", ends.eidA, ends.eidB, g.wallEid);
        return false;
    }
    g.nail.Set(nl);
    g.nailEid = 0;
    RestartRest();
    return true;
}

// n9: forty loose boxes in a grid, so the prop snapshot of a rejoining client runs many frames at its budget.
bool SpawnLooseBoxes(const FVector& spot) {
    int made = 0;
    for (int i = 0; i < kLooseBoxes; ++i) {
        const FVector at{spot.X + static_cast<float>(i % kLooseCols) * kLooseStepCm,
                         spot.Y + static_cast<float>(i / kLooseCols) * kLooseStepCm, spot.Z + kLiftCm};
        if (E::SpawnActor(g.boxCls, at)) ++made;
    }
    UE_LOGI("%s n9 staged %d of %d loose boxes", kLog, made, kLooseBoxes);
    if (made > 0) return true;
    End(Outcome::Invalid, "n9: no loose box stood");
    return false;
}

}  // namespace coop::dev::building_state_drill::detail::nail::host
