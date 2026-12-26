// coop/dev/kerfur_convert_drill_host.cpp -- see coop/dev/kerfur_convert_drill.h: the host's steps, and the arm of a
// host with no guest. The host judges at its own converge, which is over when the run that made it returns, and says
// the verdict. It bounds every step, so the guest has no bound of its own.

#include "kerfur_convert_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/kerfur_convert_host.h"  // RunsFor, RefusedFor
#include "coop/creatures/kerfur_entity.h"
#include "coop/creatures/npc_sync.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>

namespace coop::dev::kerfur_convert_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace KE = coop::kerfur_entity;
namespace CH = coop::kerfur_convert_host;
namespace DP = coop::dev::drill_props;

constexpr int      kGuest = 1;              // the guest's slot
constexpr uint64_t kBoundMs = 90000;        // a step whose event never comes says INVALID after this
constexpr uint64_t kWorldBoundMs = 180000;  // and so does a world that never comes up

enum class Step : uint8_t {
    Ready,      // the guest's world and this one's
    Made,       // the spawned creature's element id and kerfur id
    GuestOff,   // the box of the guest's turn_off
    GuestOn,    // the run of the guest's press
    GuestLeg,   // the guest's word on its mirrors
    HostBox,    // the guest's mirror of the box the host's turn_off made
    HostLeg,    // the guest's word on the host's press
    AsmoBox,    // the Asmodena box's element id
    AsmoRun,    // the run of the guest's request for it
    Hint,       // the guest's word on the hint
};

Step     g_step = Step::Ready;
const char* g_what = "";
uint64_t g_since = 0;
bool     g_ready = false, g_boxSeen = false, g_legDone = false, g_hintSeen = false;
ue_wrap::CachedObjRef g_creature, g_box;
EL::ElementId g_kerfur = EL::kInvalidId;
uint32_t g_runsBase = 0, g_refusedBase = 0;
uint64_t g_hintsBase = 0;
std::vector<void*> g_before;  // alone: the kind's creatures alive before the spawn

void Go(Step step, const char* what) {
    g_step = step;
    g_what = what;
    g_since = ::GetTickCount64();
}

// The actor of `className` that is the current form of the kerfur, or null; its element id in `eid`.
void* FormOf(const wchar_t* className, uint32_t* eid = nullptr) {
    if (g_kerfur == EL::kInvalidId) return nullptr;
    for (void* obj : Live(className)) {
        const EL::ElementId id = EL::Registry::Get().EidForActor(obj);
        if (id == EL::kInvalidId || KE::GetKerfurIdForEid(id) != g_kerfur) continue;
        if (eid) *eid = static_cast<uint32_t>(id);
        return obj;
    }
    return nullptr;
}

// Spawn `className` a few metres before the player, `right` cm to the side, its class loaded first.
void* Spawn(const wchar_t* className, void* me, float right) {
    namespace CR = ue_wrap::class_resolve;
    if (CR::ResolveClass(className, CR::AnyFamily(), CR::Load::Immediate).state != CR::ClassState::Found)
        return nullptr;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    return coop::dev::spawn_npc::SpawnAt(
        className, ue_wrap::FVector{at.X + f.X * 400.f - f.Y * right, at.Y + f.Y * 400.f + f.X * right, at.Z + 40.f});
}

// The fields a kerfur's dropKerfurProp reads for its carried disc: a red one (hasFloppy, floppyType 0).
bool GiveDisc(void* creature) {
    void* cls = R::ClassOf(creature);
    int32_t hasOff = -1;
    uint8_t hasMask = 0;
    const int32_t typeOff = R::FindPropertyOffset(cls, L"floppyType");
    if (!R::FindBoolProperty(cls, L"hasFloppy", hasOff, hasMask) || typeOff < 0) return false;
    auto* base = static_cast<uint8_t*>(creature);
    base[hasOff] = static_cast<uint8_t>(base[hasOff] | hasMask);
    *reinterpret_cast<int32_t*>(base + typeOff) = 0;
    return true;
}

// The converge of a press is over when the press returns: the box is gone and one creature stands under the kerfur's
// id. A FAIL otherwise.
bool Judge(const char* whose) {
    OI::DrainAll();  // the index trails a birth, and "no creature" decides here
    if (g_box.Get()) {
        Fail("the host ran %s press and the box still stands", whose);
        return false;
    }
    uint32_t eid = 0;
    void* const creature = FormOf(CurrentKind().creature, &eid);
    if (!creature) {
        Fail("%s press: the box went and no creature stands under kerfur id %u", whose,
             static_cast<unsigned>(g_kerfur));
        return false;
    }
    g_creature.Set(creature);
    UE_LOGI("[KERFUR-DRILL] host: %s press -- the box is gone, the creature eid=%u stands under kerfur id %u", whose,
            eid, static_cast<unsigned>(g_kerfur));
    return true;
}

// The box a turn_off made: it is there once the run that made it is over. A FAIL otherwise.
bool TakeBox(const char* whose) {
    OI::DrainAll();  // the index trails a birth, and "no box" decides here
    void* const box = FormOf(CurrentKind().box);
    if (!box) {
        Fail("%s turn_off made no box under kerfur id %u", whose, static_cast<unsigned>(g_kerfur));
        return false;
    }
    g_box.Set(box);
    return true;
}

// The host's turn_off by its own verb; the box is made inside the call.
bool HostTurnOff() {
    if (!DP::TurnOffKerfur(g_creature.Get())) {
        Invalid("the host's dropKerfurProp did not dispatch");
        return false;
    }
    return TakeBox("the host's");
}

// The spawned creature once it has its element id and kerfur id; false while it has not.
bool Enrolled(uint32_t& eid) {
    void* const creature = g_creature.Get();
    if (!creature) {
        Invalid("the spawned creature is gone before its leg");
        return false;
    }
    const EL::ElementId id = coop::npc_sync::GetNpcIdForActor(creature);
    if (id == EL::kInvalidId) return false;
    g_kerfur = KE::GetKerfurIdForEid(id);
    eid = static_cast<uint32_t>(id);
    return g_kerfur != EL::kInvalidId;
}

void ReadWords() {
    Word w;
    uint32_t v = 0;
    while (NextWord(w, v)) {
        switch (w) {
        case Word::kReady:    g_ready = true; break;
        case Word::kBoxSeen:  g_boxSeen = true; break;
        case Word::kLegDone:  g_legDone = true; break;
        case Word::kHintSeen: g_hintSeen = true; break;
        case Word::kFail:     Fail("guest: %s", Text(static_cast<Why>(v))); break;
        case Word::kInvalid:  Invalid("guest: %s", Text(static_cast<Why>(v))); break;
        default: break;
        }
    }
}

// Before the first leg: the guest's world is up and its join is over, and this host's world has settled.
void Begin() {
    coop::net::Session* const s = Sess();
    if (!s->connected() || !s->IsSlotWorldReady(kGuest)) return;
    if (!g_since) Go(Step::Ready, "the guest's ready word, the end of the join, the host's settle and the watch");
    void* const me = Me();
    coop::npc_sync::DevSpawnRefs refs;
    if (!g_ready || !coop::prop_snapshot::IsBracketClosed(kGuest) ||
        coop::join_window_baseline::IsLateWindowOpen(kGuest) || !coop::host_world_settle::Settled() || !me ||
        !coop::npc_sync::GetDevSpawnRefs(refs) || !AwardWatchLive())
        return;
    void* const creature = Spawn(CurrentKind().creature, me, 150.f);
    if (!creature) return Invalid("the kerfur did not spawn");
    g_creature.Set(creature);
    Go(Step::Made, "the creature's element id and kerfur id");
}

void Advance() {
    switch (g_step) {
    case Step::Ready:
        return Begin();
    case Step::Made: {
        uint32_t eid = 0;
        if (!Enrolled(eid)) return;
        if (CurrentArm() == Arm::Omega && !GiveDisc(g_creature.Get()))
            return Invalid("the kerfur's floppy fields did not resolve");
        g_runsBase = CH::RunsFor(kGuest);
        UE_LOGI("[KERFUR-DRILL] host: the kerfur is up, eid=%u under kerfur id %u", eid,
                static_cast<unsigned>(g_kerfur));
        Send(Word::kMade, eid);
        return Go(Step::GuestOff, "the box of the guest's turn_off");
    }
    case Step::GuestOff:
        if (CH::RunsFor(kGuest) <= g_runsBase) return;
        if (!TakeBox("the guest's")) return;
        return Go(Step::GuestOn, "the run of the guest's press");
    case Step::GuestOn:
        // The guest's two requests, its turn_off and its press.
        if (CH::RunsFor(kGuest) < g_runsBase + 2) return;
        if (!Judge("the guest's")) return;
        Send(Word::kJudge);
        return Go(Step::GuestLeg, "the guest's word on its mirrors");
    case Step::GuestLeg:
        if (!g_legDone) return;
        g_legDone = false;
        if (!HostTurnOff()) return;
        return Go(Step::HostBox, "the guest's mirror of the host's box");
    case Step::HostBox:
        if (!g_boxSeen) return;
        if (!g_box.Get()) return Invalid("the host's box is gone before its press");
        if (!PressTurnOn(g_box.Get())) return Invalid("the host's press did not dispatch");
        if (!Judge("its own")) return;
        Send(Word::kJudge);
        return Go(Step::HostLeg, "the guest's word on the host's press");
    case Step::HostLeg: {
        if (!g_legDone) return;
        if (CurrentArm() != Arm::Omega)
            return Pass("the guest's press and the host's each left one creature under kerfur id %u",
                        static_cast<unsigned>(g_kerfur));
        void* const me = Me();
        void* const box = me ? Spawn(kAsmodenaBox, me, -150.f) : nullptr;
        if (!box) return Invalid("the Asmodena box did not spawn");
        g_box.Set(box);
        return Go(Step::AsmoBox, "the Asmodena box's element id");
    }
    case Step::AsmoBox: {
        void* const box = g_box.Get();
        if (!box) return Invalid("the Asmodena box is gone before its leg");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(box);
        if (eid == EL::kInvalidId) return;
        if (ue_wrap::prop::PropFlameBaseValid(box)) return Invalid("the Asmodena box burns");
        WatchBox(box);
        g_runsBase = CH::RunsFor(kGuest);
        g_refusedBase = CH::RefusedFor(kGuest);
        g_hintsBase = coop::requester_feedback::CountsNow().hintsSent;
        Send(Word::kAsmo, static_cast<uint32_t>(eid));
        return Go(Step::AsmoRun, "the run of the guest's request for the Asmodena box");
    }
    case Step::AsmoRun:
        if (CH::RefusedFor(kGuest) > g_refusedBase) return Invalid("the request was refused before the run");
        if (CH::RunsFor(kGuest) <= g_runsBase) return;
        if (!BoxRuns()) return Invalid("the host refused the request before the box's press ran");
        if (!BoxStood()) return Fail("the host's press turned on an Asmodena box that does not burn");
        if (coop::requester_feedback::CountsNow().hintsSent <= g_hintsBase)
            return Fail("the host's press sent the guest no hint");
        return Go(Step::Hint, "the hint on the guest");
    case Step::Hint:
        if (g_hintSeen)
            return Pass("each press left one creature under kerfur id %u, and the Asmodena box stood with its hint "
                        "told to the guest", static_cast<unsigned>(g_kerfur));
        return;
    }
}

// The kind's creatures that were not alive before the spawn.
std::vector<void*> NewCreatures() {
    std::vector<void*> out;
    for (void* obj : Live(CurrentKind().creature))
        if (std::find(g_before.begin(), g_before.end(), obj) == g_before.end()) out.push_back(obj);
    return out;
}

// alone's two verbs and its verdict, in one tick: each verb converges inside its call.
void OffAndOn() {
    if (!HostTurnOff()) return;
    if (!PressTurnOn(g_box.Get())) return Invalid("alone: the press did not dispatch");
    OI::DrainAll();
    if (g_box.Get()) return Fail("alone: the box still stands after its press");
    const std::vector<void*> made = NewCreatures();
    if (made.size() != 1) return Fail("alone: %zu new creatures of the class, want one", made.size());
    const EL::ElementId eid = EL::Registry::Get().EidForActor(made.front());
    if (eid == EL::kInvalidId || KE::GetKerfurIdForEid(eid) != g_kerfur)
        return Fail("alone: the creature does not stand under kerfur id %u", static_cast<unsigned>(g_kerfur));
    if (!Me()) return Fail("alone: the player is not at the controls");
    Pass("alone: one creature under the same kerfur id %u, the player at the controls",
         static_cast<unsigned>(g_kerfur));
}

}  // namespace

void HostTick() {
    ReadWords();
    if (Ended()) return;
    Advance();
    if (!Ended() && g_since && ::GetTickCount64() - g_since > kBoundMs) Invalid("%s did not come", g_what);
}

void AloneTick() {
    if (Sess()->connected()) return Invalid("a guest is in: the alone arm wants none");
    if (!g_since) Go(Step::Ready, "the host's world, the creature lane and the watch");
    if (g_step == Step::Ready) {
        void* const me = Me();
        coop::npc_sync::DevSpawnRefs refs;
        if (!me || !coop::host_world_settle::Settled() || !coop::npc_sync::GetDevSpawnRefs(refs) || !AwardWatchLive()) {
            if (::GetTickCount64() - g_since > kWorldBoundMs) Invalid("alone: %s did not come", g_what);
            return;
        }
        OI::DrainAll();  // the index trails a birth: every creature alive now is in the list
        g_before = Live(CurrentKind().creature);
        void* const creature = Spawn(CurrentKind().creature, me, 150.f);
        if (!creature) return Invalid("alone: the kerfur did not spawn");
        g_creature.Set(creature);
        return Go(Step::Made, "the creature's element id and kerfur id");
    }
    uint32_t eid = 0;
    if (Enrolled(eid)) return OffAndOn();
    if (!Ended() && ::GetTickCount64() - g_since > kBoundMs) Invalid("alone: %s did not come", g_what);
}

void ResetHost() {
    g_step = Step::Ready;
    g_what = "";
    g_since = 0;
    g_ready = g_boxSeen = g_legDone = g_hintSeen = false;
    g_creature.Reset();
    g_box.Reset();
    g_kerfur = EL::kInvalidId;
    g_runsBase = g_refusedBase = 0;
    g_hintsBase = 0;
    g_before.clear();
}

}  // namespace coop::dev::kerfur_convert_drill::detail
