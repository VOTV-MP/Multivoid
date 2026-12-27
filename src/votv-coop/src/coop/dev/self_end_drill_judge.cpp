// coop/dev/self_end_drill_judge.cpp -- see coop/dev/self_end_drill.h: a leg's ruling, on the host, from events and counts
// alone: self_end's counts since the leg began, what the ending bodies here made, whether the thing stands, the removals
// the guest sent for it, and what the guest said. A thrown thing, a mine and an impostor each pass and fail on their own
// lines; an Open ruling waits, and turns into an Invalid at the host's bound, or once the thing is gone on both peers
// and the guest has answered about its copy.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/props/self_end.h"

#include <string>

namespace coop::dev::self_end_drill::detail {
namespace {

using coop::self_end::Refusal;

Ruling Failed(Fault fault) {
    Ruling r;
    r.state = Ruling::Fail;
    r.fault = fault;
    r.text = Text(fault);
    return r;
}

Ruling Passed(const char* how) {
    Ruling r;
    r.state = Ruling::Pass;
    r.text = how;
    return r;
}

Ruling Nothing(const char* lacked) {
    Ruling r;
    r.state = Ruling::Invalid;
    r.text = lacked;
    return r;
}

// The legs whose thing blasts: what every one of them forbids.
Ruling Blasting(const LegRead& read, const Said& said, const Counts& now) {
    const Tally& t = TallyNow();
    if (t.captures > 1) return Failed(Fault::SecondBlast);
    if (said.bodyRan && read.red != Red::LocalEnd) return Failed(Fault::GuestBody);
    if (read.view.ended && t.captures == 0)
        return Failed(read.wire > 0 ? Fault::Removed : Fault::NoCapture);
    if (said.skipped && said.cancelled && !said.told) return Failed(Fault::NeverTold);
    if (now.notRun > read.base.notRun) return Failed(Fault::NotRun);
    if (said.kept) return Failed(Fault::CopyKept);
    return {};
}

// A thrown thing that still stands: the body the word called did not end it, or the host refused the word.
Ruling Standing(const LegRead& read, const Said& said, const Counts& now) {
    if (!read.view.actor) return {};
    if (TallyNow().byWord) return Failed(Fault::BodyStands);
    if (!said.told) return {};
    // The words self_end's own log line has for a refusal.
    static constexpr const char* kRefusal[] = {"malformed", "wrong way", "sender not world-ready", "over budget",
                                               "no such prop", "not the sender's", "an answer nobody asked for"};
    static_assert(sizeof(kRefusal) / sizeof(kRefusal[0]) == static_cast<size_t>(Refusal::Count));
    for (int i = 0; i < static_cast<int>(Refusal::Count); ++i) {
        // Unasked is a look's answer refused, never a contact's word.
        if (i == static_cast<int>(Refusal::Unasked) || now.refused[i] <= read.base.refused[i]) continue;
        Ruling r = Failed(Fault::Refused);
        r.text += std::string(" (") + kRefusal[i] + ")";
        return r;
    }
    return {};
}

// A long throw from the guest's hand: it flies on past the host copy's first row, after which that copy is parked and
// feels no contact, so only the guest's word can blast it.
Ruling Thrown(const LegRead& read, const Said& said, const Counts& now) {
    const Tally& t = TallyNow();
    if (!read.view.ended) return {};
    if (t.own && !t.byWord)
        return Nothing("the host's copy met it before the guest's first row, so the throw was too short");
    if (!t.byWord || t.captures != 1 || now.ran <= read.base.ran || !said.cancelled || !said.told || !said.ended)
        return {};
    return Passed("PASS told");
}

// The short throw at the floor: the two copies race, and either may blast.
Ruling Wall(const LegRead& read, const Said& said, const Counts& now) {
    const Tally& t = TallyNow();
    if (!read.view.ended || t.captures != 1 || !said.ended) return {};
    if (t.byWord ? !(said.cancelled && said.told && now.ran > read.base.ran) : !t.own) return {};
    if (!said.waited) return Nothing("no word that waited for the id, so no wait is shown");
    return Passed(t.byWord ? "PASS told" : "PASS own");
}

Ruling Mine(const LegRead& read, const Said& said) {
    const Tally& t = TallyNow();
    if (read.offMine) return Failed(Fault::NotFelt);
    if (read.view.ended && t.captures == 1 && read.wire > 0) return Failed(Fault::GuestRemoval);
    if (read.view.ended && t.own && t.captures == 1 && said.ended) return Passed("the host's own step off blasted it");
    return {};
}

Ruling Impostor(const LegRead& read, const Said& said, const Counts& now) {
    const Tally& t = TallyNow();
    const bool asked = now.asked > read.base.asked;
    // The host kept it itself and asked nobody. Two ticks, so that a render of the last 5 s has run out.
    const bool unasked = t.judged > 1 && !asked;
    if (read.leg == Leg::Far && read.awayPhase) {
        if (now.seen > read.base.seen) return Failed(Fault::SeenByNone);
        if (read.view.ended) {
            if (now.removed <= read.base.removed) return Failed(Fault::BeforeEyes);
            if (!said.ended) return {};
            Ruling gone = Passed("asked, unseen, gone on both");
            gone.text += ", looked at from " + std::to_string(said.standM) + " m";
            return gone;
        }
    } else {
        if (read.view.ended) return Failed(Fault::BeforeEyes);
        if (asked && now.seen > read.base.seen) return Passed("asked, seen, it stands");
    }
    return unasked ? Nothing("the host sees it itself, so nobody is asked") : Ruling{};
}

Ruling Forged(const LegRead& read, const Said& said, const Counts& now) {
    if (TallyNow().byWord || now.ran > read.base.ran) return Failed(Fault::Stranger);
    if (TallyNow().own) return Nothing("the lithium ended by itself");
    for (int i = 0; i < static_cast<int>(Refusal::Count); ++i) {
        if (i == static_cast<int>(Refusal::NotAuthor) || now.refused[i] <= read.base.refused[i]) continue;
        return Nothing("the word was refused for another reason than not_author");
    }
    const int author = static_cast<int>(Refusal::NotAuthor);
    if (said.forged && read.view.actor && now.refused[author] > read.base.refused[author])
        return Passed("not_author counted, the thing stands");
    return {};
}

}  // namespace

const char* Text(Fault fault) {
    switch (fault) {
    case Fault::SecondBlast:  return "a second blast";
    case Fault::GuestBody:    return "the guest's copy ran its own ending";
    case Fault::Removed:      return "removed by slot 1 with no capture";
    case Fault::GuestRemoval: return "the guest sent a removal of it";
    case Fault::NoCapture:    return "ended with no capture";
    case Fault::NeverTold:    return "cancelled, bound, never told";
    case Fault::NotRun:       return "told, not run";
    case Fault::BeforeEyes:   return "ended before a player's eyes";
    case Fault::SeenByNone:   return "seen while no one looks";
    case Fault::Stranger:     return "a stranger's word set it off";
    case Fault::Cancelled:    return "an ending was cancelled with no guest";
    case Fault::Stands:       return "an impostor nobody sees stands";
    case Fault::Refused:      return "the host refused the guest's word";
    case Fault::BodyStands:   return "the body ran and the prop stands";
    case Fault::CopyKept:     return "the guest's copy stands after the host's end";
    case Fault::NotFelt:      return "the host's copy did not feel the guest step off";
    default:                  return "no fault";
    }
}

void Hear(Said& said, Word w, uint32_t value) {
    switch (w) {
    case Word::kReady:     said.ready = true; break;
    case Word::kActed:     said.acted = true; break;
    case Word::kCancelled: said.cancelled = true; break;
    case Word::kTold:      said.told = true; said.waited = said.waited || value != 0; break;
    case Word::kSkipped:   said.skipped = true; break;
    case Word::kBodyRan:   said.bodyRan = true; break;
    case Word::kEnded:     said.ended = true; break;
    case Word::kOnMine:    said.onMine = true; break;
    case Word::kFar:       said.apart = true; break;
    case Word::kLooking:   said.looking = true; said.standM = value; break;
    case Word::kNoStand:   said.noStand = value; break;
    case Word::kAway:      said.away = true; break;
    case Word::kForged:    said.forged = true; break;
    case Word::kHave:      said.have = true; break;
    case Word::kWalkedOff: said.walkedOff = true; break;
    case Word::kCopy:      said.copyTold = true; said.kept = said.kept || value != 0; break;
    case Word::kEcho:      said.echo = true; break;
    case Word::kInvalid:   said.invalid = true; said.why = value; break;
    default: break;
    }
}

namespace {

Ruling RuleLeg(const LegRead& read, const Said& said, const Counts& now) {
    switch (read.leg) {
    case Leg::Near:
    case Leg::Far:    return Impostor(read, said, now);
    case Leg::Forged: return Forged(read, said, now);
    default: break;
    }
    if (const Ruling bad = Blasting(read, said, now); bad.state != Ruling::Open) return bad;
    if (read.leg == Leg::Mine || read.leg == Leg::Armed) return Mine(read, said);
    if (const Ruling bad = Standing(read, said, now); bad.state != Ruling::Open) return bad;
    return read.leg == Leg::Wall ? Wall(read, said, now) : Thrown(read, said, now);
}

}  // namespace

Ruling Judge(const LegRead& read, const Said& said) {
    const Counts now = coop::self_end::CountsNow();
    Ruling r = RuleLeg(read, said, now);
    // The guest answered about its copy behind everything else it says of the leg: with the thing gone on both, a leg
    // still open will stay open.
    if (r.state != Ruling::Open || !read.view.ended || !said.copyTold) return r;
    const Tally& t = TallyNow();
    r.state = Ruling::Invalid;
    r.text = "gone on both, unjudged: captures=" + std::to_string(t.captures) + " own=" + std::to_string(t.own) +
             " byWord=" + std::to_string(t.byWord) + " ran=" + std::to_string(now.ran - read.base.ran);
    return r;
}

}  // namespace coop::dev::self_end_drill::detail
