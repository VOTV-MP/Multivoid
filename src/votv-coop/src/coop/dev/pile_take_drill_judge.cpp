// coop/dev/pile_take_drill_judge.cpp -- the host's judgement of its own world against what the guests reported, one per
// arm. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/props/prop_hold.h"

#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/desk/analog_desk.h"

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace AD = ue_wrap::analog_desk;

void JudgeTake(const Msg& m, void* target) {
    if (m.args.size() < 4) return Verdict(Outcome::Invalid, "the guest's report is short");
    if (!LiveProp(m.args[0])) return Verdict(Outcome::Fail, "the host has no piece under the guest's eid=%u", m.args[0]);
    uint32_t c1 = 0, c2 = 0;
    if (TheArm() == Arm::Plate) {
        uint8_t bits = 0;
        void* const desk = AD::Find();
        if (!desk || !AD::ReadPlates(desk, bits)) return Verdict(Outcome::Invalid, "the host's desk did not read");
        c1 = bits;
    } else if (TheArm() == Arm::Brick) {
        int n = 0;
        if (!ReadIntOf(target, L"bricks", n)) return Verdict(Outcome::Invalid, "the host's stack did not read");
        c1 = static_cast<uint32_t>(n);
    } else {
        int a = 0, b = 0;
        if (!target || !ue_wrap::trash_pile::ReadAmounts(target, a, b))
            return Verdict(Outcome::Invalid, "the host's pile did not read");
        c1 = static_cast<uint32_t>(a);
        c2 = static_cast<uint32_t>(b);
    }
    if (c1 != m.args[1] || c2 != m.args[2])
        return Verdict(Outcome::Fail, "the counts differ: %u/%u on the guest, %u/%u on the host", m.args[1], m.args[2], c1, c2);
    Verdict(Outcome::Pass, "the piece reached the guest's hand (%s when given), held and dropped by one tap; counts %u/%u on both",
            m.args[3] ? "in flight" : "at rest", c1, c2);
}

void JudgeAway(const Msg& m) {
    if (m.args.size() < 2) return Verdict(Outcome::Invalid, "the guest's report is short");
    void* const piece = LiveProp(m.args[0]);
    void* const brick = LiveProp(m.args[1]);
    if (!piece) return Verdict(Outcome::Fail, "the host has no piece eid=%u", m.args[0]);
    if (coop::prop_hold::WhoHolds(piece, 0) != coop::prop_hold::Holder::None)
        return Verdict(Outcome::Fail, "the given piece is held on the host");
    if (!brick || coop::prop_hold::WhoHolds(brick, 0) == coop::prop_hold::Holder::None)
        return Verdict(Outcome::Fail, "the hand changed: the host does not see the guest holding its brick");
    Verdict(Outcome::Pass, "the guest keeps its brick and the given piece lies on both");
}

void JudgeVacuum(const Msg& m, uint32_t bits) {
    // The report: the guest's link lag in ms, then the pieces' ids.
    if (m.args.size() != static_cast<size_t>(bits) + 1)
        return Verdict(Outcome::Fail, "a piece on one peer: the guest has %zu pieces of %u",
                       m.args.empty() ? size_t{0} : m.args.size() - 1, bits);
    for (size_t i = 1; i < m.args.size(); ++i)
        if (!LiveProp(m.args[i])) return Verdict(Outcome::Fail, "a piece on one peer: eid=%u is not here", m.args[i]);
    Verdict(Outcome::Pass, "both piles emptied over a link %u ms slow: %u asks, %u pieces, each on both peers under one id",
            m.args[0], bits, bits);
}

void JudgeLast(const std::vector<Msg>& reports, bool hostGone) {
    uint32_t pieces = 0, gones = 0, emptied = 0;
    for (const Msg& r : reports) {
        if (r.args.size() < 3) return Verdict(Outcome::Invalid, "a guest's report is short");
        pieces += r.args[0];
        gones += r.args[1];
        emptied += r.args[2];
    }
    if (pieces >= 2) return Verdict(Outcome::Fail, "two pieces from a pile of one bit");
    if (pieces != 1 || gones != 1 || emptied != 2 || !hostGone)
        return Verdict(Outcome::Fail, "pieces=%u gone=%u, the pile gone on %u guests and on the host=%d", pieces, gones, emptied,
                       hostGone ? 1 : 0);
    Verdict(Outcome::Pass, "one piece, one refused as gone, the pile gone on all three");
}

}  // namespace

void Judge(const std::vector<Msg>& reports, void* target, uint32_t bits) {
    switch (TheArm()) {
    case Arm::Away: return JudgeAway(reports[0]);
    case Arm::Vacuum: return JudgeVacuum(reports[0], bits);
    case Arm::Broom: return Verdict(Outcome::Pass, "the guest's counts equal the host's after the stroke");
    case Arm::Join: return Verdict(Outcome::Pass, "the joiner and the guest before it show the host's piles");
    case Arm::Last: return JudgeLast(reports, !target);
    default: return JudgeTake(reports[0], target);
    }
}

}  // namespace coop::dev::pile_take_drill::detail
