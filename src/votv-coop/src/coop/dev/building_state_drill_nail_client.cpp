// coop/dev/building_state_drill_nail_client.cpp -- the building state drill's nail steps, the clients' half: each nail mark is
// judged once the ops before it on the lane have been applied, and a step that is owed a product event (the copy's LINKED,
// the box's End, the host's drop bound) waits for it and never for a clock; a FAIL is said the moment the
// expected state cannot come. The first client judges n1..n8, the rejoined client n9. See coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "building_state_drill_nail_host.h"  // StartBedWalk: the host's move and this client's are one act
#include "build_state_probe_detail.h"     // ReadBoolField, FnOf and PushRoot: one copy of each
#include "constraint_join_drill_detail.h"  // the carry of a box by the bot director

#include "coop/building/building_adopt.h"
#include "coop/building/building_apply.h"
#include "coop/building/building_nail.h"
#include "coop/dev/building_state_drill.h"  // IsNailGuardArm
#include "coop/dev/drill_ground.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/props/constraint_ties.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_hold_claim.h"
#include "coop/props/prop_syncer.h"
#include "coop/props/remote_prop.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill::detail::nail {
namespace {

namespace BP  = coop::dev::build_state_probe::detail;
namespace CJ  = coop::dev::constraint_join_drill::detail;
namespace DG  = coop::dev::drill_ground;
namespace BN  = coop::building_nail;
namespace BA  = coop::building_adopt;
namespace NL  = ue_wrap::nail;
namespace PDS = coop::prop_drive_stream;
namespace PS  = harness::autotest::peer_signal;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace BS  = coop::building_state;
using coop::rig_verdict::Outcome;
using ue_wrap::FVector;

constexpr const wchar_t* kDropClass = L"prop_nail_C";
constexpr float    kRelCm = 1.f;           // a copy's relative transform is the host's within this (location)
constexpr float    kRelDeg = 0.5f;         // and this (rotation)
constexpr float    kPoseCm = 5.f;          // a box stands within this of the host's rest
constexpr float    kMovedCm = 1.f;         // a push that moves a box or B more than this found no pin or joint
constexpr float    kPushCmPerS = 400.f;    // a velocity change along +Y, as the probe's m15
constexpr float    kDropCm = 50.f;         // a nailDrop with no element id this near a copy's spot is the copy's own
constexpr float    kWorldCm = 1.f;         // the pinned copy stands this near the host's nail
constexpr uint32_t kPushTicks = 60;        // a push is read this many ticks after it

// A mark read off the wire, kept until the ops before it on the lane have been applied. `stage` and the samples are the
// judge's own state for a step that acts (a push, a carry) before it decides.
struct Held {
    BS::NailMark m;
    uint64_t     atMs = 0;
    int          stage = 0;
    uint32_t     tick0 = 0;
    FVector      p0{}, q0{};
};
std::vector<Held> g_held;
uint32_t g_tick = 0;
uint32_t g_holdsBase = 0;  // BN::HoldsTaken() when the previous step was decided: a step reports the holds taken since

// The end holds taken since the previous step was decided (the lane's count restarts at a world change).
uint32_t StepHolds() {
    const uint32_t now = BN::HoldsTaken();
    if (now < g_holdsBase) g_holdsBase = 0;
    return now - g_holdsBase;
}
uint32_t g_eidA = 0, g_eidB = 0;   // n1's pair, as its mark named it
uint64_t g_sinceMs = 0;            // an End counts only from here (GetTickCount64, the clock RecentEnds stamps in)
FVector  g_endSpot{};              // n6: where the pair's copy stood
CJ::CarryAct g_carry;
struct SeenEnd {
    uint32_t eid;
    uint64_t atMs;
};
std::vector<SeenEnd> g_ends;

void Report(char, const char* why) { End(Outcome::Invalid, "%s", why); }

// The first client's move: once the host stands at the base bed it walks there itself, and says so. The rejoined client and the
// second client stay where they are.
std::shared_ptr<coop::director::BackgroundWalk> g_bedWalk;
bool g_bedSaid = false;

void BedTick() {
    if (g_bedSaid || IsRejoined() || coop::players::Registry::Get().LocalPeerId() != 1) return;
    if (!g_bedWalk) {
        std::string unused;
        if (PS::Peek("bsd-bed-go", unused)) g_bedWalk = host::StartBedWalk("the first client");  // null: INVALID said
        return;
    }
    if (host::BedWalkState(*g_bedWalk, "the first client") <= 0) return;
    g_bedSaid = true;
    PS::Mark(Named("bsd-bed").c_str());
}

void* NailCopy(uint32_t eid) {
    auto* row = coop::element::BuildingMirrors().Get(eid);
    return row ? row->LiveActor() : nullptr;
}

void* PropOf(uint32_t eid) { return eid ? coop::remote_prop::ResolveLiveActorByEid(eid) : nullptr; }

// The Ends this peer applied to the copies, kept as they come: RecentEnds holds the last few, so it is read every tick.
void PollEnds() {
    PDS::AppliedEnd ends[PDS::kRecentEnds];
    const size_t n = PDS::RecentEnds(ends, PDS::kRecentEnds);
    for (size_t k = n; k-- > 0;) {
        bool seen = false;
        for (const SeenEnd& s : g_ends) seen = seen || (s.eid == ends[k].eid && s.atMs == ends[k].atMs);
        if (!seen) g_ends.push_back({ends[k].eid, ends[k].atMs});
    }
}

bool EndSince(uint32_t eid, uint64_t sinceMs) {
    for (const SeenEnd& s : g_ends)
        if (s.eid == eid && s.atMs >= sinceMs) return true;
    return false;
}

// Empty when the copy is attached to the element the mark names, at its relative transform; else what differs.
std::string AttachDiff(void* copy, const BS::NailSuffix& s) {
    void* parent = nullptr;
    FVector loc{};
    ue_wrap::FRotator rot{};
    if (!E::GetAttachParentActor(copy, parent) || !NL::ReadRelativeTransform(copy, loc, rot)) return "its attachment could not be read";
    char buf[220];
    if (EidOf(parent) != s.parentEid) {
        std::snprintf(buf, sizeof(buf), "it is attached to eid %u, the host's is attached to eid %u", EidOf(parent), s.parentEid);
        return buf;
    }
    const FVector want{s.relLoc[0], s.relLoc[1], s.relLoc[2]};
    if (DG::Dist(loc, want) > kRelCm || AngleDiff(rot.Pitch, s.relRot[0]) > kRelDeg || AngleDiff(rot.Yaw, s.relRot[1]) > kRelDeg ||
        AngleDiff(rot.Roll, s.relRot[2]) > kRelDeg) {
        std::snprintf(buf, sizeof(buf), "its relative transform (%.1f,%.1f,%.1f | %.1f,%.1f,%.1f) is not the host's (%.1f,%.1f,%.1f | %.1f,%.1f,%.1f)",
                      static_cast<double>(loc.X), static_cast<double>(loc.Y), static_cast<double>(loc.Z),
                      static_cast<double>(rot.Pitch), static_cast<double>(rot.Yaw), static_cast<double>(rot.Roll),
                      static_cast<double>(s.relLoc[0]), static_cast<double>(s.relLoc[1]), static_cast<double>(s.relLoc[2]),
                      static_cast<double>(s.relRot[0]), static_cast<double>(s.relRot[1]), static_cast<double>(s.relRot[2]));
        return buf;
    }
    return std::string();
}

// How many ties the index holds on a mirror (0 for none or no mirror).
size_t TiesOn(void* mirror) {
    void* tied[8];
    return mirror ? coop::constraint_ties::TiesOf(mirror, tied, 8) : 0;
}

// A box's pose against the host's: false (and a FAIL said) when it stands further than kPoseCm.
bool BoxAt(const char* step, const char* name, void* box, const float (&pose)[6]) {
    FVector at{};
    if (!box || !E::TryGetActorLocation(box, at)) {
        End(Outcome::Fail, "%s: box %s has no copy to read", step, name);
        return false;
    }
    const float d = DG::Dist(at, FVector{pose[0], pose[1], pose[2]});
    if (d <= kPoseCm) return true;
    End(Outcome::Fail, "%s: box %s's copy stands %.1f cm from the host's rest (bound %.0f cm)", step, name, static_cast<double>(d),
        static_cast<double>(kPoseCm));
    return false;
}

void Ok(const char* step) { UE_LOGI("building-state: %s ok at the mark", step); }

// ---- what a step waits on ----

// The copy of `eid` is owed its LINK: it stands and is in the table (a state was applied) but has not linked.
bool AwaitsLink(uint32_t eid) { return NailCopy(eid) && BN::Tracks(eid) && !BN::IsLinked(eid); }

bool Waits(const Held& h) {
    const BS::NailMark& m = h.m;
    if (IsRejoined() && !BA::ReplaySettled()) return true;
    if (coop::building_apply::IsPending(m.nailEid)) return true;
    switch (m.step) {
    case kStepPair: case kStepPair2: case kStepSingle: case kStepHammer: case kStepPinned: case kStepPinnedWall: case kStepJoinFirst:
    case kStepJoinNew:
        return AwaitsLink(m.nailEid);
    case kStepHostCarry:  // both boxes' rows have ended since the host's let-go
        return !(EndSince(g_eidA, g_sinceMs) && EndSince(g_eidB, g_sinceMs));
    case kStepClientCarry:  // box A's row is this client's own and ended at its release; B's is the host's, and has ended
        return !EndSince(g_eidB, g_sinceMs);
    case kStepEndGone:  // the nail's destroy applied and the host's drop bound here
        return m.dropEid != 0 && !PropOf(m.dropEid);
    default: return false;
    }
}

// ---- the judges: each returns true once it has decided (said ok, or FAILed and ended the run) ----

// A copy that is missing, or that no state was ever applied to, FAILs the step.
void* LinkedCopy(const char* step, uint32_t eid) {
    void* const copy = NailCopy(eid);
    if (!copy) {
        End(Outcome::Fail, "%s: no copy of the nail eid=%u stands at the mark, and no hold or parked birth waits for one", step, eid);
        return nullptr;
    }
    if (!BN::IsLinked(eid)) {
        End(Outcome::Fail, "%s: the copy of the nail eid=%u was given no state, so it is in no link table and never links", step, eid);
        return nullptr;
    }
    return copy;
}

// The copy's ends are the mirrors of the host's ends, by element id.
bool EndsAre(const char* step, void* copy, const BS::NailSuffix& s) {
    void* a = nullptr;
    void* b = nullptr;
    NL::EndActors(copy, a, b);
    if (EidOf(a) == s.eidA && EidOf(b) == s.eidB) return true;
    End(Outcome::Fail, "%s: the copy's ends (eid %u, %u) are not the host's (eid %u, %u)", step, EidOf(a), EidOf(b), s.eidA, s.eidB);
    return false;
}

bool Attached(const char* step, void* copy, const BS::NailSuffix& s) {
    const std::string diff = AttachDiff(copy, s);
    if (diff.empty()) return true;
    End(Outcome::Fail, "%s: the copy differs: %s", step, diff.c_str());
    return false;
}

// n1, after the push on mirror A has been read: the copy and the instrument.
bool JudgePair(Held& h) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy("n1", m.nailEid);
    if (!copy) return true;
    void* const a = PropOf(m.ends.eidA);
    void* const b = PropOf(m.ends.eidB);
    if (h.stage == 0) {
        if (!a || !b) {
            End(Outcome::Fail, "n1: a mirror of the pair is not bound here (A=%d B=%d)", a ? 1 : 0, b ? 1 : 0);
            return true;
        }
        const PDS::dev::DriveView v = PDS::dev::ViewOf(m.ends.eidB);
        if (v.rows != 0 && !v.endApplied) return false;  // B's row is open: the push is read on a box nothing drives
        if (!E::TryGetActorLocation(b, h.q0) || !BP::PushRoot(a, kPushCmPerS)) {
            End(Outcome::Invalid, "n3: the push on mirror A could not be made");
            return true;
        }
        h.stage = 1;
        h.tick0 = g_tick;
        return false;
    }
    if (g_tick - h.tick0 < kPushTicks) return false;
    FVector now{};
    E::TryGetActorLocation(b, now);
    const float moved = DG::Dist(now, h.q0);
    UE_LOGI("building-state: n3 instrument: a push on mirror A moved B %.2f cm in %u ticks", static_cast<double>(moved), kPushTicks);
    if (!EndsAre("n1", copy, m.ends)) return true;
    const int nailed = BP::ReadBoolField(copy, L"nailed");
    if (nailed != m.nailed) {
        End(Outcome::Fail, "n1: the copy's nailed flag is %d, the host's is %u", nailed, static_cast<unsigned>(m.nailed));
        return true;
    }
    if (!Attached("n1", copy, m.ends)) return true;
    const size_t ta = TiesOn(a), tb = TiesOn(b);
    if (ta || tb) {
        End(Outcome::Fail, "n1: the client's tie index holds %zu tie(s) on mirror A and %zu on mirror B: the copy kept its constraint "
                           "(the push moved B %.2f cm)", ta, tb, static_cast<double>(moved));
        return true;
    }
    if (moved > kMovedCm) {
        End(Outcome::Fail, "n3: a push on mirror A moved mirror B %.2f cm with B's row closed: a joint still holds them (bound %.0f cm)",
            static_cast<double>(moved), static_cast<double>(kMovedCm));
        return true;
    }
    UE_LOGI("building-state: n1 ok -- the copy links the two mirrors, attached as the host's, no tie; end holds taken=%u", StepHolds());
    g_eidA = m.ends.eidA;
    g_eidB = m.ends.eidB;
    g_sinceMs = ::GetTickCount64();
    PS::Mark(Named("bsd-n1").c_str());
    return true;
}

// n2 and n3: both boxes stand where the host's rest, and the copy rides its parent at the host's relative transform.
bool JudgeFollow(const Held& h, const char* step, const char* signal) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy(step, m.nailEid);
    if (!copy) return true;
    if (!BoxAt(step, "A", PropOf(g_eidA), m.poseA) || !BoxAt(step, "B", PropOf(g_eidB), m.poseB) || !Attached(step, copy, m.ends)) return true;
    Ok(step);
    PS::Mark(Named(signal).c_str());
    return true;
}

// n3's act: this client takes box A and carries it. Done once the carry has ended and the box is let go.
bool Carry(Held& h) {
    if (h.stage == 0) {
        void* const a = PropOf(g_eidA);
        if (!a) {
            End(Outcome::Invalid, "n3: this client has no copy of box A to carry");
            return true;
        }
        g_carry.Begin(a, FVector{-1.f, 0.f, 0.f}, 'C', CJ::kCarryCm, &Report);
        h.stage = 1;
    }
    const CJ::CarryAct::Status st = g_carry.Tick();
    if (st == CJ::CarryAct::Status::Working) return false;
    if (st == CJ::CarryAct::Status::Done) g_sinceMs = ::GetTickCount64();  // an End after the let-go is the carry's
    return true;
}

// n4: the host's broken body: the copy is broken and attached as the host's.
bool JudgeBroken(const Held& h) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy("n4", m.nailEid);
    if (!copy) return true;
    const int broken = BP::ReadBoolField(copy, L"broken");
    if (broken != m.broken) {
        End(Outcome::Fail, "n4: the copy's broken flag is %d, the host's is %u: the host's state did not reach it", broken,
            static_cast<unsigned>(m.broken));
        return true;
    }
    if (!Attached("n4", copy, m.ends)) return true;
    Ok("n4");
    PS::Mark(Named("bsd-n4").c_str());
    return true;
}

bool CalledOn(void* obj, const wchar_t* name, const wchar_t* param, float value, void* actorParam) {
    void* fn = BP::FnOf(obj, name);
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    if (param && !f.Set<float>(param, value)) return false;
    if (actorParam && !f.Set<void*>(L"DestroyedActor", actorParam)) return false;
    return ue_wrap::Call(obj, f);
}

// A prop_nail_C with no element id within kDropCm of `at`: a drop this peer made on its own. The distance, or a negative.
float LocalDropNear(const FVector& at) {
    for (void* o : R::FindObjectsByClass(kDropClass)) {
        FVector p{};
        if (EidOf(o) == 0 && E::TryGetActorLocation(o, p) && DG::Dist(p, at) <= kDropCm) return DG::Dist(p, at);
    }
    return -1.f;
}

// n5's verdict after one of the client's own calls: the copy still stands and no drop of this client's own does. FAILs (and
// returns true) when the copy is gone or a nailDrop with no element id stands within kDropCm of where the copy was.
bool InertBroken(uint32_t eid, const FVector& at, const char* after) {
    const bool standing = NailCopy(eid) != nullptr;
    const float drop = LocalDropNear(at);
    if (standing && drop < 0.f) return false;
    End(Outcome::Fail, "n5: after the client's own %s the copy is %s and a nailDrop with no element id stands %.1f cm from it", after,
        standing ? "standing" : "gone", static_cast<double>(drop));
    return true;
}

// n5: this client's own addDamage, then d2 on its copy: both cancelled, so the copy stands and no drop of its own is made.
// Each call is judged at once: a copy that addDamage ended has no d2 to take, and its FAIL names addDamage.
bool JudgeInert(const Held& h) {
    const BS::NailMark& m = h.m;
    void* const copy = NailCopy(m.nailEid);
    FVector at{};
    if (!copy || !E::TryGetActorLocation(copy, at)) {
        End(Outcome::Fail, "n5: the copy is gone before the client's own calls");
        return true;
    }
    if (!CalledOn(copy, L"addDamage", L"damage", 100.f, nullptr)) {
        End(Outcome::Invalid, "n5: addDamage could not be called on the copy");
        return true;
    }
    if (InertBroken(m.nailEid, at, "addDamage")) return true;
    void* const standing = NailCopy(m.nailEid);
    void* a = nullptr;
    void* b = nullptr;
    NL::EndActors(standing, a, b);
    if (!CalledOn(standing, L"d2", nullptr, 0.f, b)) {
        End(Outcome::Invalid, "n5: d2 could not be called on the copy");
        return true;
    }
    if (InertBroken(m.nailEid, at, "addDamage and d2")) return true;
    Ok("n5");
    PS::Mark(Named("bsd-n5").c_str());
    return true;
}

// n6's setup, and the nail hit arms': the nail's copy stands and links; where it stands is kept.
bool JudgePair2(const Held& h) {
    void* const copy = LinkedCopy(IsNailHitArm() ? ArmName() : "n6", h.m.nailEid);
    if (!copy) return true;
    E::TryGetActorLocation(copy, g_endSpot);
    PS::Mark(Named("bsd-n6a").c_str());
    return true;
}

// n6: the host destroyed an end: the nail is gone and no drop of this peer's own stands beside it. The nail hit arms end the same
// way, by a client's swing: the host's nail was destroyed and its destroy sent.
bool JudgeEndGone(const Held& h) {
    const BS::NailMark& m = h.m;
    const char* const step = IsNailHitArm() ? ArmName() : "n6";
    if (NailCopy(m.nailEid)) {
        End(Outcome::Fail, "%s: the host destroyed the nail (%s), and the copy of eid=%u still stands at the mark", step,
            IsNailHitArm() ? "a client's swing" : "the pair's end", m.nailEid);
        return true;
    }
    const float dc = LocalDropNear(g_endSpot);
    const float dh = LocalDropNear(FVector{m.poseB[0], m.poseB[1], m.poseB[2]});
    if (dc >= 0.f || dh >= 0.f) {
        End(Outcome::Fail, "%s: a nailDrop with no element id stands %.1f cm from the copy's last spot and %.1f cm from the host's drop: "
                           "this client made a drop of its own", step, static_cast<double>(dc), static_cast<double>(dh));
        return true;
    }
    Ok(step);
    PS::Mark(Named("bsd-n6").c_str());
    return true;
}

// n7: the single nail the host carried with its box: the copy rides the box's mirror at the host's relative transform.
bool JudgeSingle(const Held& h) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy("n7", m.nailEid);
    if (!copy) return true;
    void* parent = nullptr;
    E::GetAttachParentActor(copy, parent);
    if (!parent || parent != PropOf(m.ends.eidA)) {
        End(Outcome::Fail, "n7: the single nail's copy is not attached to its box's mirror (eid %u)", m.ends.eidA);
        return true;
    }
    if (!Attached("n7", copy, m.ends)) return true;
    Ok("n7 (single)");
    PS::Mark(Named("bsd-n7a").c_str());
    return true;
}

// n7, the hammer: the host's addDamage paired the nail; the copy's ends are both mirrors and no tie stands.
bool JudgeHammer(const Held& h) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy("n7", m.nailEid);
    if (!copy) return true;
    if (!m.ends.eidA || !m.ends.eidB || !EndsAre("n7", copy, m.ends)) {
        if (!m.ends.eidA || !m.ends.eidB) End(Outcome::Invalid, "n7: the host's hammered nail names no two ends");
        return true;
    }
    const size_t ta = TiesOn(PropOf(m.ends.eidA)), tb = TiesOn(PropOf(m.ends.eidB));
    if (ta || tb) {
        End(Outcome::Fail, "n7: after the hammer the client's tie index holds %zu tie(s) on box A and %zu on box B", ta, tb);
        return true;
    }
    Ok("n7 (hammer)");
    PS::Mark(Named("bsd-n7b").c_str());
    return true;
}

// n8, the Landscape half's last act: this client asks to push the pinned box (a body-push claim, as its body's push sends one), and
// the host must refuse it as pinned. The host's
// answer is the event: a grant is the FAIL, a refusal for another reason says INVALID.
uint32_t g_claimGranted0 = 0, g_claimRefused0 = 0, g_claimPinned0 = 0;
bool g_claimSent = false;
std::shared_ptr<coop::director::BackgroundWalk> g_claimWalk;
std::unique_ptr<coop::director::AimedGrab> g_pinGrab;
uint32_t g_letGos0 = 0;
bool g_grabbed = false;

// The claim refused, this client grabs the box: its own copy's nail, or the host, must take it out of the hand. A grab
// nobody refuses ends in the host driving the box for this client, and the host says that FAIL (the nail steps' host file).
bool JudgePinnedGrab(const char* step, const char* signal, void* box) {
    using coop::director::GrabState;
    if (!g_pinGrab) {
        g_letGos0 = coop::prop_hold_claim::DrillLetGos();
        g_pinGrab = std::make_unique<coop::director::AimedGrab>(coop::players::Registry::Get().Local(), box);
    }
    if (coop::prop_hold_claim::DrillLetGos() > g_letGos0) {
        UE_LOGI("building-state: %s: this client's grab of the pinned box was taken out of its hand", step);
        Ok(step);
        PS::Mark(Named(signal).c_str());
        return true;
    }
    if (g_grabbed) return false;
    const GrabState st = g_pinGrab->Tick();
    g_grabbed = st == GrabState::Grabbed;
    if (st != GrabState::Failed) return false;
    End(Outcome::Invalid, "%s: the grab of the pinned box could not be made: %s", step, g_pinGrab->Why());
    return true;
}
constexpr int kClaimWalkS = 120;

// n8's guard arms, ahead of the claim: the client swings a crowbar at the pinned box, so the host elects no syncer for it.
// The swing waits for `bsd-n8hand`, the host's word that the crowbar is in this hand; the host judges the swing and marks
// `bsd-n8swung` (the nail steps' host file). The hand empties again for the grab.
constexpr int kSwingAimTicks = 60;  // the aim settles on the pose stream: the host judges the swing's facing by it
int  g_swingTicks = 0;
bool g_swung = false;

bool SwingAtPinned(const char* step, void* box) {
    void* const me = coop::players::Registry::Get().Local();
    void* const controller = me ? E::GetController(me) : nullptr;
    FVector middle{}, extent{};
    if (!controller || !E::GetActorBounds(box, /*onlyColliding=*/true, middle, extent)) {
        End(Outcome::Invalid, "%s: no aim at the pinned box for the swing", step);
        return false;
    }
    if (g_swingTicks == 0) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C")) {
            End(Outcome::Invalid, "%s: the crowbar could not be taken into the hand", step);
            return false;
        }
        E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), middle));
    }
    if (++g_swingTicks < kSwingAimTicks) return false;
    if (!g_swung) {
        std::string hand;
        if (!PS::Peek("bsd-n8hand", hand)) return false;
        g_swung = coop::dev::drill_hand::SwingAt(box, middle);
        if (!g_swung) End(Outcome::Invalid, "%s: the swing at the pinned box did not run", step);
        return false;
    }
    std::string unused;
    if (!PS::Peek("bsd-n8swung", unused)) return false;
    if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) {
        End(Outcome::Invalid, "%s: the hand did not empty after the swing", step);
        return false;
    }
    return true;
}

bool JudgePinnedClaim(Held& h, const char* step, const char* signal, void* box) {
    namespace SY = coop::prop_syncer;
    const auto pinned = static_cast<uint8_t>(coop::net::PropSyncRefusal::Pinned);
    // The claim is sent from beside the box, so the host judges it within reach: the pin is what must refuse it.
    if (!g_claimWalk) {
        FVector at{};
        if (!CJ::StandOf(box, FVector{-1.f, 0.f, 0.f}, at) || !(g_claimWalk = coop::director::StartBackgroundWalk(at, CJ::kStandReachCm, kClaimWalkS, false, box))) {
            End(Outcome::Invalid, "%s: the walk to the pinned box did not start", step);
            return true;
        }
        return false;
    }
    if (!g_claimSent) {
        const int ws = g_claimWalk->state.load();   // 0 running, 1 arrived, 2 failed
        if (ws == 0) return false;
        if (ws != 1) {
            End(Outcome::Invalid, "%s: the walk to the pinned box did not arrive", step);
            return true;
        }
        if (IsNailGuardArm() && !SwingAtPinned(step, box)) return Done();
        g_claimGranted0 = SY::dev::CountOf(SY::dev::Count::Granted);
        g_claimRefused0 = SY::dev::CountOf(SY::dev::Count::Refused);
        g_claimPinned0 = SY::dev::RefusedBy(pinned);
        g_claimSent = SY::Claim(box, coop::net::PropSyncReason::BodyPush);
        if (!g_claimSent) End(Outcome::Invalid, "%s: the push claim of the pinned box could not be sent", step);
        return !g_claimSent;
    }
    if (SY::dev::RefusedBy(pinned) > g_claimPinned0) {
        UE_LOGI("building-state: %s: the host refused this client's push claim of the pinned box (pinned)", step);
        h.stage = 3;
        return JudgePinnedGrab(step, signal, box);
    }
    if (SY::dev::CountOf(SY::dev::Count::Granted) > g_claimGranted0) {
        End(Outcome::Fail, "%s: the host granted this client's push claim of the box nailed to the Landscape", step);
        return true;
    }
    if (SY::dev::CountOf(SY::dev::Count::Refused) > g_claimRefused0) {
        End(Outcome::Invalid, "%s: the host refused the push claim of the pinned box for another reason than its pin", step);
        return true;
    }
    return false;
}

// n8: a box pinned to the Landscape (`wall` false) or to a wall the host built (`wall` true) holds still under a push, and its
// nail's copy stands where the host's does. The wall's B end is a building element: the copy's B end is the wall's copy. The
// wall is bound by the time the nail arrives, so the copy links with no hold.
bool JudgePinned(Held& h, const char* step, const char* signal, bool wall) {
    const BS::NailMark& m = h.m;
    void* const copy = LinkedCopy(step, m.nailEid);
    if (!copy) return true;
    void* const box = PropOf(m.ends.eidA);
    if (h.stage == 0) {
        if (wall && (m.ends.eidB == 0 || !EndsAre(step, copy, m.ends))) {
            if (m.ends.eidB == 0) End(Outcome::Invalid, "%s: the host's nail names no wall element as its B end", step);
            return true;
        }
        if (!box || !E::TryGetActorLocation(box, h.p0) || !BP::PushRoot(box, kPushCmPerS)) {
            End(Outcome::Invalid, "%s: the push on the pinned box's mirror could not be made", step);
            return true;
        }
        h.stage = 1;
        h.tick0 = g_tick;
        return false;
    }
    if (h.stage == 2) return JudgePinnedClaim(h, step, signal, box);
    if (h.stage == 3) return JudgePinnedGrab(step, signal, box);
    if (g_tick - h.tick0 < kPushTicks) return false;
    FVector now{}, nail{};
    E::TryGetActorLocation(box, now);
    E::TryGetActorLocation(copy, nail);
    const float moved = DG::Dist(now, h.p0);
    const float off = DG::Dist(nail, FVector{m.poseB[0], m.poseB[1], m.poseB[2]});
    if (moved > kMovedCm) {
        End(Outcome::Fail, "%s: a push moved the pinned box's mirror %.2f cm in %u ticks: its pin to the %s is gone", step,
            static_cast<double>(moved), kPushTicks, wall ? "wall" : "Landscape");
        return true;
    }
    if (!wall && off > kWorldCm) {  // the wall mark's B pose is the wall's, not the nail's
        End(Outcome::Fail, "%s: the Landscape nail's copy stands %.2f cm from the host's", step, static_cast<double>(off));
        return true;
    }
    // The wall is bound before the nail arrives, so no hold is expected: this step does not reach the building's bind (the
    // nail selftest covers a hold that waits on one).
    if (wall)
        UE_LOGI("building-state: %s link: held=%u by this step (0 expected: the wall was bound first), B end is the wall (eid %u)",
                step, StepHolds(), m.ends.eidB);
    if (!wall) {   // the Landscape's pin: this client's push claim of the box is the host's to refuse, and the grab its own to let go
        h.stage = 2;
        return JudgePinnedClaim(h, step, signal, box);
    }
    Ok(step);
    PS::Mark(Named(signal).c_str());
    return true;
}

// n9: the rejoined world holds the host's nail once, linked to its mirrors as the host's, broken as the host's, no tie.
bool JudgeJoin(const Held& h) {
    const BS::NailMark& m = h.m;
    const char* const step = m.step == kStepJoinFirst ? "n9 (the pair broken since n4)" : "n9 (the pair nailed in the window)";
    void* const copy = LinkedCopy("n9", m.nailEid);
    if (!copy) return true;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(copy);
    const int copies = key.empty() ? -1 : CountOf(key);
    if (copies != 1) {
        if (copies < 0) End(Outcome::Invalid, "n9: the copy's key could not be read or the world walked");
        else End(Outcome::Fail, "n9: %d copies of the nail eid=%u carry its key after the replay settled, expected 1", copies, m.nailEid);
        return true;
    }
    const int broken = BP::ReadBoolField(copy, L"broken");
    if (broken != m.broken) {
        End(Outcome::Fail, "n9: the copy's broken flag is %d, the host's is %u", broken, static_cast<unsigned>(m.broken));
        return true;
    }
    if (!EndsAre("n9", copy, m.ends) || !Attached("n9", copy, m.ends)) return true;
    const size_t ta = TiesOn(PropOf(m.ends.eidA)), tb = TiesOn(PropOf(m.ends.eidB));
    if (ta || tb) {
        End(Outcome::Fail, "n9: the rejoined client's tie index holds %zu tie(s) on mirror A and %zu on mirror B", ta, tb);
        return true;
    }
    UE_LOGI("building-state: %s ok -- the copy stands once, linked, as the host's; end holds taken=%u", step, StepHolds());
    if (m.step == kStepJoinNew) PS::Mark(Named("bsd-n9").c_str());
    return true;
}

// The judge of one mark: true when it has decided and the mark is spent.
bool Judge(Held& h) {
    switch (h.m.step) {
    case kStepPair: return JudgePair(h);
    case kStepHostCarry: return JudgeFollow(h, "n2", "bsd-n2");
    case kStepClientGo: return Carry(h);
    case kStepClientCarry: return JudgeFollow(h, "n3", "bsd-n3");
    case kStepBroken: return JudgeBroken(h) && (Done() || JudgeInert(h));  // n5 follows n4 on this client, by its own act
    case kStepPair2: return JudgePair2(h);
    case kStepEndGone: return JudgeEndGone(h);
    case kStepSingle: return JudgeSingle(h);
    case kStepHammer: return JudgeHammer(h);
    case kStepPinned: return JudgePinned(h, "n8", "bsd-n8", false);
    case kStepPinnedWall: return JudgePinned(h, "n8 (wall)", "bsd-n8w", true);
    case kStepLife1Done: UE_LOGI("building-state: client life 1 done"); return true;
    case kStepJoinFirst: case kStepJoinNew: return JudgeJoin(h);
    default: return true;
    }
}

}  // namespace

void ClientOnMark(const BS::Decoded& op) {
    if (Done()) return;
    const uint8_t step = op.nailMark.step;
    const bool joinStep = step >= kStepJoinFirst;
    // The first life's marks went to the first life; the rejoin's are the join's. Only the first client judges n1..n8.
    const bool mine = IsRejoined() ? joinStep : (!joinStep && (step == kStepLife1Done || coop::players::Registry::Get().LocalPeerId() == 1));
    if (!mine) return;
    Held h;
    h.m = op.nailMark;
    h.atMs = coop::net::NowMs();
    g_held.push_back(h);
}

// Judges the held marks in the order they came, each once the ops before it have been applied; a mark whose op never is, or a
// step whose own act never ends, says INVALID.
void ClientTick() {
    if (Done()) return;
    ++g_tick;
    BedTick();
    PollEnds();
    if (IsNailHitArm()) hit::ClientTick();   // the walk, the probe and the swings; the marks below judge the nail and its end
    while (!g_held.empty() && !Done()) {
        Held& h = g_held.front();
        const bool late = coop::net::NowMs() - h.atMs >= kNailBoundMs;
        if (h.stage == 0 && Waits(h)) {
            if (late) End(Outcome::Invalid, "the ops for the nail mark of step %u were still not applied %llu s after it", static_cast<unsigned>(h.m.step),
                          static_cast<unsigned long long>(kNailBoundMs / 1000));
            return;
        }
        if (!Judge(h)) {
            if (late && h.m.step != kStepClientGo)
                End(Outcome::Invalid, "the nail step %u did not finish %llu s after its mark", static_cast<unsigned>(h.m.step),
                    static_cast<unsigned long long>(kNailBoundMs / 1000));
            return;
        }
        g_held.erase(g_held.begin());
        g_holdsBase = BN::HoldsTaken();
    }
}

}  // namespace coop::dev::building_state_drill::detail::nail
