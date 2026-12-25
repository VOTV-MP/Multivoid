// coop/dev/away_drill_host.cpp -- see coop/dev/away_drill_detail.h. The host: away behind other windows before the guest
// comes, then stood beside it, reading the mark on its plate after each word, with the last red of the run.

#include "away_drill_detail.h"

#include "coop/dev/nameplate_stage.h"
#include "coop/input/input_owner.h"
#include "coop/net/session.h"
#include "coop/player/away_state.h"
#include "coop/player/plate_style.h"
#include "coop/player/puppet_drive.h"
#include "coop/session/host_world_settle.h"
#include "ui/nameplate_compose.h"

#include <cstdio>

namespace coop::dev::away_drill::detail {
namespace {

namespace RV    = coop::rig_verdict;
namespace IO    = coop::input::input_owner;
namespace stage = coop::dev::nameplate_stage;

enum class Step { Start, OwnAway, WaitGuest, Stage, Listen, Read, RedRead };

Step        g_step = Step::Start;
uint64_t    g_behindSince = 0;      // when this host first read another window in front
bool        g_awayBefore = false;   // the host was away while the guest was not yet in the world
stage::Move g_move;
Word        g_word = Word::Stop;    // the guest's word being read
uint32_t    g_poses = 0;            // the guest's poses taken when it arrived

void Go(Step s, const char* missing, uint64_t boundMs = kStepBoundMs) {
    g_step = s;
    Advance(missing, boundMs);
}

bool FreshPoses() { return coop::puppet_drive::PosesTaken(kGuestSlot) - g_poses >= kFreshPoses; }

// What the guest's word says its plate must hold.
bool MarkDue(Word w) { return w == Word::Away || w == Word::MenuAway; }

const char* WordName(Word w) {
    switch (w) {
        case Word::Away:     return "away behind other windows";
        case Word::Back:     return "back";
        case Word::MenuAway: return "away in its pause menu";
        case Word::MenuBack: return "back from its pause menu";
        case Word::RedNoBit: return "red, away with no away bit sent";
        case Word::RedBack:  return "back, before the last red";
        default:             return "?";
    }
}

// The guest's word named, and fresh poses of it behind: the mark on its plate is judged.
void ReadWord() {
    if (!FreshPoses()) return;
    const char* why = "";
    const Mark mark = ReadMark(kGuestSlot, why);
    if (mark == Mark::NotInView) return;
    if (mark == Mark::Unreadable) { Verdict(RV::Outcome::Invalid, "%s", why); return; }
    if (mark == Mark::Wrong) { Verdict(RV::Outcome::Fail, "%s: %s", WordName(g_word), why); return; }
    const bool due = MarkDue(g_word), shown = mark == Mark::Shown;
    if (shown != due) {
        if (g_word == Word::RedNoBit) {
            Verdict(RV::Outcome::Fail, "the red did not bite: the mark stands on the guest's plate with no away bit sent");
            return;
        }
        Verdict(RV::Outcome::Fail, "the guest is %s and its plate %s the mark", WordName(g_word),
                shown ? "shows" : "does not show");
        return;
    }
    Say("read: the guest %s, its plate %s the mark", WordName(g_word), shown ? "shows" : "does not show");
    if (g_word == Word::RedBack) {   // no mark read; now the mark that never collapses, on the same guest
        ui::nameplate_compose::DevNeverCollapse(true);
        g_poses = coop::puppet_drive::PosesTaken(kGuestSlot);
        Go(Step::RedRead, "reading of the guest's plate under the red");
        return;
    }
    Send(Word::Seen);
    Go(Step::Listen, "next word of the guest");
}

// The red of the host's own side: a mark that never collapses is shown on a guest that is back.
void ReadRed() {
    if (!FreshPoses()) return;
    const char* why = "";
    const Mark mark = ReadMark(kGuestSlot, why);
    if (mark == Mark::NotInView) return;
    if (mark == Mark::Unreadable) { Verdict(RV::Outcome::Invalid, "%s", why); return; }
    if (mark == Mark::Wrong) { Verdict(RV::Outcome::Fail, "under the red: %s", why); return; }
    if (mark != Mark::Shown) {
        Verdict(RV::Outcome::Fail, "the red did not bite: a mark told never to collapse is not shown on a guest that is back");
        return;
    }
    Say("red: a mark that never collapses is read on a guest that is back, so the reading refuses it");
    ui::nameplate_compose::DevNeverCollapse(false);
    Send(Word::Seen);
    Go(Step::Listen, "next word of the guest");
}

void Take() {
    Word w{};
    uint32_t value = 0;
    if (!TakeWord(w, value)) return;
    if (w == Word::Done) {
        Verdict(RV::Outcome::Pass, "the host read the mark on the guest's plate exactly while the guest was away (behind other "
                "windows, in its pause menu), the guest read the host's, and the three reds were refused");
        return;
    }
    g_word = w;
    g_poses = coop::puppet_drive::PosesTaken(kGuestSlot);
    if (w != Word::Away && w != Word::Back && w != Word::MenuAway && w != Word::MenuBack && w != Word::RedNoBit &&
        w != Word::RedBack) {
        Verdict(RV::Outcome::Invalid, "the guest said word %u, which the host does not read", static_cast<unsigned>(w));
        return;
    }
    Go(Step::Read, "reading of the guest's plate, fresh poses of it and its plate in view");
}

}  // namespace

void HostTick(uint64_t nowMs) {
    // The host's window has no seam: every step stands on its answer, this peer's or the guest's reading of it.
    if (IO::ForegroundNow() == IO::Front::Ours) {
        Verdict(RV::Outcome::Invalid, "the host's game window %s",
                g_step == Step::Start ? "is in front at the start" : "came in front during the drill");
        return;
    }
    if (g_step != Step::Start && !TheSession().IsSlotWorldReady(kGuestSlot) && coop::away_state::Away()) g_awayBefore = true;
    switch (g_step) {
    case Step::Start:
        if (!coop::plate_style::Current().away) {
            Verdict(RV::Outcome::Invalid, "the host's plate style shows no away mark, so it can read none");
            return;
        }
        g_behindSince = nowMs;
        Go(Step::OwnAway, "3 s of this window behind others");
        return;
    case Step::OwnAway:
        if (nowMs - g_behindSince < coop::away_state::kAwayAfterMs) return;
        if (!coop::away_state::Away()) {
            Verdict(RV::Outcome::Fail, "the host's window has been behind others for 3 s and the host is not away");
            return;
        }
        Say("is away: its window has been behind others for 3 s");
        Go(Step::WaitGuest, "guest in the world with its drill on", kJoinBoundMs);
        return;
    case Step::WaitGuest: {
        if (!coop::host_world_settle::Settled() || !TheSession().IsSlotWorldReady(kGuestSlot)) return;
        if (!Expect(Word::Ready)) return;
        Send(Word::HostAway, g_awayBefore ? 1 : 0);
        Go(Step::Stage, "host standing beside the guest", kStepBoundMs);
        return;
    }
    case Step::Stage: {
        char why[200];
        switch (stage::Step(g_move, kGuestSlot, Since(), nowMs, "away_drill:", Ticks(), why, sizeof(why))) {
            case stage::State::Going: return;
            case stage::State::Invalid: Verdict(RV::Outcome::Invalid, "%s", why); return;
            case stage::State::Stood: break;
        }
        Send(Word::Stood);
        Go(Step::Listen, "next word of the guest");
        return;
    }
    case Step::Listen:
        Take();
        return;
    case Step::Read:
        ReadWord();
        return;
    case Step::RedRead:
        ReadRed();
        return;
    }
}

}  // namespace coop::dev::away_drill::detail
