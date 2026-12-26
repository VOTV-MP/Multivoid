// coop/dev/kerfur_convert_drill_guest.cpp -- see coop/dev/kerfur_convert_drill.h: the guest's steps. It turns the
// kerfur off and presses its box, reads its mirrors at the host's word, and sends what it found wrong at once. The
// host bounds every wait, so none here has a bound of its own.

#include "kerfur_convert_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>

namespace coop::dev::kerfur_convert_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DP = coop::dev::drill_props;
using Clock = std::chrono::steady_clock;

constexpr const wchar_t* kCarriedDisc = L"prop_floppyDisc_R_C";  // floppyType 0 (lib_C::floppyFromType)
constexpr const wchar_t* kLocalDisc   = L"prop_floppyDisc_G_C";  // the guest's own, told apart by class
// The observation window after the turn_off is applied: the old ghost custody destroyed an un-adopted disc 4 s
// after its claim, so a disc alive 6 s after the apply outlived it. A window, not a readiness wait: the defect
// under test is a timeout.
constexpr auto kSurviveWindow = std::chrono::seconds(6);

enum class Step : uint8_t {
    Ready,     // the load tail and the watch
    Made,      // the mirror of the creature the host spawned
    Off,       // the turn_off applied
    Disc,      // omega: the disc's window
    On,        // the press applied and the host's word
    Box,       // the box mirror of the host's turn_off
    HostOn,    // the host's press applied and its word
    Asmo,      // the Asmodena box's mirror
    Hint,      // the host's hint
    Over,
};

Step     g_step = Step::Ready;
bool     g_made = false, g_asmo = false;
uint32_t g_judges = 0;
uint32_t g_creatureEid = 0, g_boxEid = 0, g_asmoEid = 0;
std::vector<uint32_t> g_creaturesBefore, g_boxesBefore, g_carriedBefore;  // mirror eids present before a step
void*    g_localDisc = nullptr;
int32_t  g_localDiscIdx = -1;
Clock::time_point g_offAppliedAt{};
int      g_carriedArrived = 0;
uint64_t g_hintsBase = 0;

void Say(Word w, Why why) {
    g_step = Step::Over;
    UE_LOGW("[KERFUR-DRILL] client %s: %s", w == Word::kFail ? "FAIL" : "INVALID", Text(why));
    Send(w, static_cast<uint32_t>(why));
}
void Failed(Why why) { Say(Word::kFail, why); }
void Unmeasured(Why why) { Say(Word::kInvalid, why); }

std::vector<uint32_t> Eids(const wchar_t* className) {
    std::vector<uint32_t> out;
    for (EL::Element* el : Mirrors(className)) out.push_back(static_cast<uint32_t>(el->GetId()));
    return out;
}

// The mirrors of a class that are not among `before`.
std::vector<uint32_t> NewEids(const wchar_t* className, const std::vector<uint32_t>& before) {
    std::vector<uint32_t> out;
    for (uint32_t eid : Eids(className))
        if (std::find(before.begin(), before.end(), eid) == before.end()) out.push_back(eid);
    return out;
}

void* MirrorActor(const wchar_t* className, uint32_t eid) {
    for (EL::Element* el : Mirrors(className))
        if (static_cast<uint32_t>(el->GetId()) == eid) return el->GetActor();
    return nullptr;
}

void ReadWords() {
    Word w;
    uint32_t v = 0;
    while (NextWord(w, v)) {
        switch (w) {
        case Word::kMade:  g_made = true; g_creatureEid = v; break;
        case Word::kJudge: ++g_judges; break;
        case Word::kAsmo:  g_asmo = true; g_asmoEid = v; break;
        case Word::kDone:  g_step = Step::Over; break;
        default: break;
        }
    }
}

// The turn_off by the verb, on the creature's mirror; omega with a disc of the guest's own lying beside it.
void TurnOff(void* creature) {
    if (CurrentArm() == Arm::Omega) {
        ue_wrap::FVector loc{};
        if (!E::TryGetActorLocation(creature, loc)) return Unmeasured(Why::NoCreatureMirror);
        void* discCls = R::FindClass(kLocalDisc);
        g_localDisc = discCls ? E::SpawnActor(discCls, ue_wrap::FVector{loc.X + 200.f, loc.Y, loc.Z}) : nullptr;
        if (!g_localDisc) return Unmeasured(Why::NoGreenDisc);
        g_localDiscIdx = R::InternalIndexOf(g_localDisc);
        g_carriedBefore = Eids(kCarriedDisc);
    }
    g_boxesBefore = Eids(CurrentKind().box);
    const int32_t idx = R::InternalIndexOf(creature);
    UE_LOGI("[KERFUR-DRILL] client: turning the kerfur mirror eid=%u off (dropKerfurProp)", g_creatureEid);
    if (!DP::TurnOffKerfur(creature)) return Unmeasured(Why::NoDispatch);
    if (!R::IsLiveByIndex(creature, idx)) return Failed(Why::CreatureRanHere);
    g_step = Step::Off;
}

// The press on the box mirror: the box must stand when the call returns, the host being the one that turns it on. A
// gamer or coloured box turns on inside the pressed body itself, so there that body must not run either (a refused
// one runs no post); the ordinary box's runs and calls the verb that is refused.
void Press() {
    void* const box = MirrorActor(CurrentKind().box, g_boxEid);
    if (!box) return Unmeasured(Why::BoxGone);
    g_creaturesBefore = Eids(CurrentKind().creature);
    const int32_t idx = R::InternalIndexOf(box);
    UE_LOGI("[KERFUR-DRILL] client: pressing the box mirror eid=%u (actionOptionIndex)", g_boxEid);
    WatchBox(box);
    if (!PressTurnOn(box)) return Unmeasured(Why::NoDispatch);
    if ((CurrentArm() != Arm::Omega && BoxRuns()) || !R::IsLiveByIndex(box, idx)) return Failed(Why::BoxRanHere);
    g_step = Step::On;
}

// A press is applied here: the box's mirror is gone and a creature mirror stands. False while it is not, and when
// what stands is wrong.
bool Applied() {
    const Kind& kind = CurrentKind();
    if (MirrorActor(kind.box, g_boxEid)) return false;
    const std::vector<uint32_t> made = NewEids(kind.creature, g_creaturesBefore);
    if (made.empty()) return false;
    if (made.size() != 1) {
        Failed(Why::NotOneCreature);
        return false;
    }
    if (Live(kind.creature).size() != Mirrors(kind.creature).size()) {
        Failed(Why::LocalCreature);
        return false;
    }
    g_creatureEid = made.front();
    UE_LOGI("[KERFUR-DRILL] client: the box mirror eid=%u is gone, the creature mirror is eid=%u", g_boxEid,
            g_creatureEid);
    return true;
}

bool DiscsHeld() {
    const bool discAlive = g_localDisc && R::IsLiveByIndex(g_localDisc, g_localDiscIdx);
    UE_LOGI("[KERFUR-DRILL] client: the green disc is %s; the carried red disc arrived %d time(s) (want 1)",
            discAlive ? "ALIVE" : "GONE", g_carriedArrived);
    if (!discAlive) {
        Failed(Why::OwnDiscGone);
        return false;
    }
    if (g_carriedArrived != 1) {
        Failed(Why::CarriedDisc);
        return false;
    }
    return true;
}

}  // namespace

void GuestTick() {
    ReadWords();
    const Kind& kind = CurrentKind();
    switch (g_step) {
    case Step::Ready:
        if (!coop::join_membership_sweep::HasLoadTailQuiesced() || !AwardWatchLive()) return;
        Send(Word::kReady);
        g_step = Step::Made;
        return;
    case Step::Made: {
        if (!g_made) return;
        void* const creature = MirrorActor(kind.creature, g_creatureEid);
        if (creature) TurnOff(creature);
        return;
    }
    case Step::Off: {
        if (MirrorActor(kind.creature, g_creatureEid)) return;  // the creature mirror still stands
        const std::vector<uint32_t> boxes = NewEids(kind.box, g_boxesBefore);
        if (boxes.empty()) return;
        g_boxEid = boxes.front();
        if (CurrentArm() != Arm::Omega) return Press();
        g_offAppliedAt = Clock::now();
        g_step = Step::Disc;
        return;
    }
    case Step::Disc:
        if (Clock::now() - g_offAppliedAt < kSurviveWindow) return;
        g_carriedArrived = static_cast<int>(NewEids(kCarriedDisc, g_carriedBefore).size());
        if (!DiscsHeld()) return;
        return Press();
    case Step::On:
        if (g_judges < 1 || !Applied()) return;
        g_boxesBefore = Eids(kind.box);
        g_creaturesBefore = Eids(kind.creature);
        Send(Word::kLegDone);
        g_step = Step::Box;
        return;
    case Step::Box: {
        const std::vector<uint32_t> boxes = NewEids(kind.box, g_boxesBefore);
        if (boxes.empty()) return;
        if (boxes.size() != 1) return Failed(Why::NotOneBox);
        g_boxEid = boxes.front();
        Send(Word::kBoxSeen);
        g_step = Step::HostOn;
        return;
    }
    case Step::HostOn:
        if (g_judges < 2 || !Applied()) return;
        Send(Word::kLegDone);
        g_step = CurrentArm() == Arm::Omega ? Step::Asmo : Step::Over;
        return;
    case Step::Asmo: {
        if (!g_asmo || !MirrorActor(kAsmodenaBox, g_asmoEid)) return;
        g_hintsBase = coop::requester_feedback::CountsNow().hintsTold;
        coop::net::KerfurConvertPayload p{};
        p.elementId = g_asmoEid;
        p.toProp = 0;
        if (!Sess()->SendReliable(coop::net::ReliableKind::KerfurConvertRequest, &p, sizeof(p)))
            return Unmeasured(Why::NoRequest);
        UE_LOGI("[KERFUR-DRILL] client: asked for the Asmodena box eid=%u to turn on", g_asmoEid);
        g_step = Step::Hint;
        return;
    }
    case Step::Hint:
        if (coop::requester_feedback::CountsNow().hintsTold <= g_hintsBase) return;
        Send(Word::kHintSeen);
        g_step = Step::Over;
        return;
    case Step::Over:
        return;
    }
}

void ResetGuest() {
    g_step = Step::Ready;
    g_made = g_asmo = false;
    g_judges = 0;
    g_creatureEid = g_boxEid = g_asmoEid = 0;
    g_creaturesBefore.clear();
    g_boxesBefore.clear();
    g_carriedBefore.clear();
    g_localDisc = nullptr;
    g_localDiscIdx = -1;
    g_carriedArrived = 0;
    g_hintsBase = 0;
}

}  // namespace coop::dev::kerfur_convert_drill::detail
