// coop/dev/building_state_drill_rug_client.cpp -- the rug arm's client judging, and its own lay, take-up and picker calls,
// each of which must be cancelled; see coop/dev/building_state_drill.h.
// Each mark is judged once the op before it has been applied; the words beside it, written by the host before the mark was
// sent, carry what the op does not (a rug's class, type and picture file name, the ids of the rolls).

#include "building_state_drill_detail.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_inert.h"
#include "coop/building/building_inert_rug.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "coop/player/players_registry.h"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill::detail::rug {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace BS = coop::building_state;
namespace RI = coop::building_inert_rug;
using coop::rig_verdict::Outcome;

void* CopyOf(uint32_t eid) {
    auto* row = coop::element::BuildingMirrors().Get(eid);
    return row ? row->LiveActor() : nullptr;
}

// The words the host wrote beside `op`'s mark; false when there are none.
bool Words(const BS::Decoded& op, std::string& out) {
    return PS::Peek(SignalName(op.mark.step, op.eid).c_str(), out);
}

bool WordsOrInvalid(const BS::Decoded& op, std::string& out) {
    if (Words(op, out)) return true;
    End(Outcome::Invalid, "the host wrote no words beside the mark of step %u", static_cast<unsigned>(op.mark.step));
    return false;
}

bool IsRoll(void* actor) {
    const std::wstring name = R::ClassNameOf(actor);
    return BS::SameClassName(name, L"prop_rug_C") || BS::SameClassName(name, L"prop_rug_c_C");
}

// A rug the mark says stands: its copy at the host's place with its key, once, and of the host's class, type and picture.
bool JudgeRug(const BS::Decoded& op, const std::string& facts, const char* leg) {
    if (!JudgeStands(op, leg)) return false;
    const int n = CountOf(op.mark.key);
    if (n != 1) {
        End(Outcome::Fail, "%s: %d piece(s) carry the key '%s' of the mark of step %u, expected 1", leg, n,
            Narrow(op.mark.key).c_str(), static_cast<unsigned>(op.mark.step));
        return false;
    }
    const std::string diff = FactsDiff(CopyOf(op.eid), facts);
    if (!diff.empty()) {
        End(Outcome::Fail, "%s: the copy of eid=%u differs at the mark of step %u: %s", leg, op.eid,
            static_cast<unsigned>(op.mark.step), diff.c_str());
        return false;
    }
    return true;
}

// r3: one of the client's own calls. The thing it was made on still stands, the world holds as many rugs and rolls, and the
// row that cancels it answered once, asking for the hint when the call is a player's act and for none when it is not.
bool Try(const char* what, const char* thing, void* on, RI::RugRow row, bool (*call)(void*)) {
    const int rugs = CountRugs(), rolls = CountRolls();
    const uint32_t cancelled = RI::Cancelled(row), hints = coop::building_inert::dev::HintsAsked();
    const uint32_t asks = row == RI::RugRow::PlaceGround ? 0 : 1;
    if (!on || rugs < 0 || rolls < 0 || !call(on)) {
        End(Outcome::Invalid, "r3: the client could not make its own call (%s)", what);
        return false;
    }
    if (!R::IsLive(on)) {
        End(Outcome::Fail, "r3: after %s the %s is gone", what, thing);
        return false;
    }
    const int rugsNow = CountRugs(), rollsNow = CountRolls();
    if (rugsNow != rugs || rollsNow != rolls) {
        End(Outcome::Fail, "r3: after %s the client holds %d rugs and %d rolls, from %d and %d", what, rugsNow, rollsNow,
            rugs, rolls);
        return false;
    }
    if (RI::Cancelled(row) != cancelled + 1) {
        End(Outcome::Fail, "r3: %s was not cancelled (%u cancels, expected %u)", what, RI::Cancelled(row), cancelled + 1);
        return false;
    }
    if (coop::building_inert::dev::HintsAsked() != hints + asks) {
        End(Outcome::Fail, "r3: %s asked for %u hint(s), expected %u", what, coop::building_inert::dev::HintsAsked() - hints, asks);
        return false;
    }
    UE_LOGI("building-state: r3 ok -- %s was cancelled", what);
    return true;
}

bool LayAction(void* roll) { return CallAction(roll, 4); }
bool TakeAction(void* rug) { return CallAction(rug, 7); }
bool PickerAction(void* rug) { return CallAction(rug, 4); }
bool SetActive(void* roll) { return ue_wrap::prop::CallSetPropProps(roll, false, false, true, false); }
bool LayFromHand(void* roll) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(roll), L"playerHandUse_LMB"));
    return f.valid() && f.Set<void*>(L"player", coop::players::Registry::Get().Local()) && ue_wrap::Call(roll, f);
}

struct Refused {
    uint32_t d = 0, e = 0, b = 0, c = 0;  // the plain and the custom roll, the rug to take up and the painted one
};

bool Parse(const std::string& words, Refused& out) {
    std::istringstream in(words);
    return static_cast<bool>(in >> out.d >> out.e >> out.b >> out.c);
}

void JudgeRefused(const BS::Decoded& op) {
    std::string words;
    Refused ids;
    if (!WordsOrInvalid(op, words)) return;
    if (!Parse(words, ids)) {
        End(Outcome::Invalid, "r3: the host's words could not be read: %s", words.c_str());
        return;
    }
    void* const d = PropOf(ids.d);
    void* const e = PropOf(ids.e);
    void* const b = CopyOf(ids.b);
    void* const c = CopyOf(ids.c);
    if (Try("the lay action on the plain roll", "roll", d, RI::RugRow::RollAct, &LayAction) &&
        Try("the plain roll set active", "roll", d, RI::RugRow::PlaceGround, &SetActive) &&
        Try("the custom roll set active", "roll", e, RI::RugRow::PlaceGround, &SetActive) &&
        Try("the plain roll laid from the hand", "roll", d, RI::RugRow::PlaceHand, &LayFromHand) &&
        Try("the custom roll laid from the hand", "roll", e, RI::RugRow::PlaceHand, &LayFromHand) &&
        Try("the take-up of a rug", "rug", b, RI::RugRow::TakeUp, &TakeAction) &&
        Try("the picker of a rug", "rug", c, RI::RugRow::Picker, &PickerAction))
        PS::Mark(Named("bsd-rugok3").c_str());
}

// r5: the replay met the first rug as the copy the save brought (it never vanished and came back), and had to build only the
// one laid after the save was cut.
bool JudgeMet(const BS::Decoded& op) {
    using coop::building_adopt::Resolution;
    const bool inSave = op.mark.step == kStepJoinFirst;
    const Resolution was = coop::building_adopt::ResolutionOf(op.eid);
    if (was == (inSave ? Resolution::Bound : Resolution::Lacking)) return true;
    End(Outcome::Fail, "r5: the replay met the rug eid=%u of step %u as %u, expected %s", op.eid,
        static_cast<unsigned>(op.mark.step), static_cast<unsigned>(was),
        inSave ? "the copy its save brought" : "a rug with no copy here");
    return false;
}

// r5: the counts of rugs and rolls are the host's, and no key stands twice.
bool JudgeCounts(int rugs, int rolls) {
    const int rugsNow = CountRugs(), rollsNow = CountRolls();
    if (rugsNow != rugs || rollsNow != rolls) {
        End(Outcome::Fail, "r5: the rejoined client holds %d rugs and %d rolls, the host %d and %d", rugsNow, rollsNow, rugs,
            rolls);
        return false;
    }
    std::vector<void*> all;
    std::vector<std::wstring> keys;
    if (!Rugs(all)) {
        End(Outcome::Invalid, "r5: the client's world could not be walked");
        return false;
    }
    for (void* rug : all) keys.push_back(ue_wrap::prop::GetInteractableKeyString(rug));
    std::sort(keys.begin(), keys.end());
    const auto twice = std::adjacent_find(keys.begin(), keys.end());
    if (twice != keys.end()) {
        End(Outcome::Fail, "r5: two rugs carry the key '%s' in the rejoined world", Narrow(*twice).c_str());
        return false;
    }
    return true;
}

}  // namespace

// Whether the mark has to wait for a mirror the op before it does not bring: a roll, or a rug's copy.
bool ClientWaits(const BS::Decoded& op) {
    std::string words;
    if (!Words(op, words)) return false;  // the judge says what is wrong
    if (op.mark.step == kStepRefuse) {
        Refused ids;
        return Parse(words, ids) && (!PropOf(ids.d) || !PropOf(ids.e) || !CopyOf(ids.b) || !CopyOf(ids.c));
    }
    if (op.mark.step == kStepTaken || op.mark.step == kStepJoinGone) {
        uint32_t roll = 0;
        std::istringstream in(words);
        return (in >> roll) && !PropOf(roll);
    }
    return false;
}

void ClientJudge(const BS::Decoded& op) {
    std::string words, facts[3];
    uint32_t roll = 0;
    switch (op.mark.step) {
    case kStepLaid:
    case kStepLaidLast:
    case kStepPicked: {
        if (!WordsOrInvalid(op, words)) return;
        std::istringstream in(words);
        in >> roll >> facts[0] >> facts[1] >> facts[2];
        const char* const leg = op.mark.step == kStepPicked ? "r2" : "r1";
        if (!JudgeRug(op, facts[0] + " " + facts[1] + " " + facts[2], leg)) return;
        if (roll && PropOf(roll)) {
            End(Outcome::Fail, "r1: the roll the host laid this rug from still stands (eid=%u)", roll);
            return;
        }
        if (op.mark.step == kStepLaidLast) PS::Mark(Named("bsd-rugok1").c_str());
        if (op.mark.step == kStepPicked) PS::Mark(Named("bsd-rugok2").c_str());
        return;
    }
    case kStepRefuse: JudgeRefused(op); return;
    case kStepTaken:
    case kStepJoinGone: {
        const char* const leg = op.mark.step == kStepTaken ? "r4" : "r5";
        if (!WordsOrInvalid(op, words) || !JudgeGone(op, leg)) return;
        std::istringstream in(words);
        in >> roll;
        void* const now = PropOf(roll);
        if (!now || !IsRoll(now)) {
            End(Outcome::Fail, "%s: the roll of the rug the host took up does not stand (eid=%u)", leg, roll);
            return;
        }
        if (op.mark.step == kStepTaken) PS::Mark(Named("bsd-rugok4").c_str());
        return;
    }
    case kStepLife1Done: UE_LOGI("building-state: client life 1 done"); return;
    case kStepJoinFirst:
    case kStepJoinNew: {
        if (!WordsOrInvalid(op, words)) return;
        std::istringstream in(words);
        int rugs = -1, rolls = -1;
        in >> roll >> facts[0] >> facts[1] >> facts[2] >> rugs >> rolls;
        if (!JudgeRug(op, facts[0] + " " + facts[1] + " " + facts[2], "r5") || !JudgeMet(op)) return;
        if (op.mark.step == kStepJoinNew && JudgeCounts(rugs, rolls)) {  // the last mark of the rejoin
            PS::Mark("bsd-rug-joined");
            UE_LOGI("building-state: client life 2 done");
        }
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::building_state_drill::detail::rug
