// coop/dev/content_proof_share.cpp -- the share leg of the content drill (see coop/dev/content_proof.h): a MEASURE of what a board
// fan-out costs a joiner's Save, on ONE client's two joins. Client 2's first join has no fan-out running (its Save is the baseline);
// the host then inks four boards and moves their revisions every couple of seconds, and tells client 2, which says so in its own
// log (the rig's rejoin marker); the rig kills it and relaunches it, and its REJOIN's Save runs under the fan-out. The verdict is
// the 20% rule of the sheet (section 7): the rejoin's rate of bytes over milliseconds within 1.2 times the first join's, which
// the lane's egress budget keeps (content_budget.cpp); with content_dense_boards the boards are noise at the PNG bound, and
// with content_budget_off (the red) the lane is unbudgeted and the leg says FAIL, at the rejoin's 1.2x deadline when its Save is
// still streaming then, else at its end. It says INVALID when no fan-out stream ran against the rejoin's Save. With
// content_share_measure the deadline does not fail the leg: a progress line every 10 s, then the `MEASURE share.ratio` line.

#include "content_proof_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/whiteboard.h"
#include "coop/player/slot_count.h"
#include "coop/save/save_transfer.h"

namespace coop::dev::content_proof::detail {
namespace {

namespace OCD = coop::object_content::dev;
namespace WBK = coop::object_content::whiteboard;

constexpr int kBystander = 1, kJoiner = 2;   // the fan-out's other client, and the one that joins twice
constexpr int kBoards = 4;
constexpr int kInkRows = 300;            // rows of random width inked on each board, so its picture does not compress to nothing
constexpr uint64_t kBumpEveryMs = 2200;  // past the lane's two seconds between two fan-outs of a board
constexpr double kRule = 1.2;            // the join's rate within 20% of the join alone
constexpr uint64_t kProgressEveryMs = 10000;   // content_share_measure: the progress line's period

struct Sent {
    bool have = false;
    uint32_t bytes = 0;
    int64_t ms = 0;
};
Sent g_sent[coop::players::kMaxPeers];

struct Begun {
    bool have = false;
    uint32_t bytes = 0;
    uint64_t at = 0;   // Now() at the Begin
};
Begun g_begun[coop::players::kMaxPeers];

void OnBegin(int slot, uint32_t bytes) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_begun[slot] = Begun{true, bytes, Now()};
}

void OnSent(int slot, uint32_t bytes, int64_t ms) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_sent[slot] = Sent{true, bytes, ms};
}

struct State {
    int st = 0, frames = 0;
    uint64_t nextBump = 0;
    int streams = 0;       // the fan-out streams to the bystander since the rejoin's Save was cut
    bool cut = false;
    bool beginSaid = false;   // the rejoin's begin Fact line is printed
    double deadlineMs = 0;    // the rejoin's Save must have ended this long after its begin
    uint64_t nextProgress = 0;   // content_share_measure: when the next progress line is due
    Sent base;             // the joiner's first Save, with no fan-out running
};
State g_sh;

}  // namespace

void ShareArm() {
    if (CurrentLeg() != Leg::Share) return;
    coop::save_transfer::dev::SetSentObserver(&OnSent);
    coop::save_transfer::dev::SetBeginObserver(&OnBegin);
}

void ShareEvent(const Ev& e) {
    State& s = g_sh;
    if (e.code == HJoinCut && e.slot == kJoiner) {
        s.cut = true;
        s.streams = 0;
    } else if (e.code == HStream && e.slot == kBystander && s.cut) {
        ++s.streams;
    }
}

void ShareTick(coop::net::Session& sess) {
    State& s = g_sh;
    static const bool measure = coop::config::ResolveFlag(coop::config_registry::rows::content_share_measure);
    switch (s.st) {
    case 0: {
        const Sent a = g_sent[kJoiner];
        if (!a.have || a.ms <= 0 || a.bytes == 0) return Invalid("no baseline: the joiner's first Save timing line never came");
        for (int k = 0; k < kBoards; ++k)
            if (!InkMany(k, kInkRows)) return Invalid("a board did not take the heavy ink: %s", InkWhy());
        s.base = a;
        g_sent[kJoiner] = Sent{};   // the next Save timing of this slot is the rejoin's
        g_begun[kJoiner] = Begun{};   // and the next Begin
        Fact("baseline: the joiner's first Save was %u bytes in %lld ms", a.bytes, static_cast<long long>(a.ms));
        s.st = 1;
        return;
    }
    case 1:
        if (++s.frames <= kSettleFrames) return;
        Fact("LOAD running: %d boards inked, their revisions move every %llu ms; the joiner rejoins now", kBoards,
             static_cast<unsigned long long>(kBumpEveryMs));
        s.nextBump = Now();
        s.st = 2;
        SendCmd(sess, kJoiner, CmdLoad, -1);
        return;
    case 2: {
        if (Now() >= s.nextBump) {
            for (int k = 0; k < kBoards; ++k) OCD::ForceBump(WBK::kKind, KeyOfBoard(k));
            s.nextBump = Now() + kBumpEveryMs;
        }
        const Sent& b = g_sent[kJoiner];
        if (!b.have) {
            // The rejoin's Save is streaming: past its 1.2x deadline the rule is broken whatever its end says, so say it now.
            const Begun& g = g_begun[kJoiner];
            if (!g.have) return;
            const double alone = static_cast<double>(s.base.ms) / static_cast<double>(s.base.bytes);
            if (!s.beginSaid) {
                s.beginSaid = true;
                s.deadlineMs = kRule * alone * static_cast<double>(g.bytes);
                Fact("the rejoin's Save begins: %u bytes, its 1.2x deadline %.0f ms after the begin", g.bytes, s.deadlineMs);
            }
            const uint64_t since = Now() - g.at;
            if (measure) {
                // content_share_measure: no deadline, a progress line every kProgressEveryMs until the Save's end.
                if (Now() >= s.nextProgress) {
                    s.nextProgress = Now() + kProgressEveryMs;
                    Fact("the rejoin's Save streams: %llu ms after its begin, %lld of %u bytes sent",
                         static_cast<unsigned long long>(since), static_cast<long long>(coop::save_transfer::dev::SentBytesFor(kJoiner)),
                         g.bytes);
                }
                return;
            }
            if (static_cast<double>(since) > s.deadlineMs)
                Fail("share: the 20%% rule is broken: the rejoin's Save of %u bytes is still streaming %llu ms after its begin, "
                     "past its 1.2x deadline of %.0f ms", g.bytes, static_cast<unsigned long long>(since), s.deadlineMs);
            return;
        }
        const Sent& a = s.base;
        if (b.ms <= 0 || b.bytes == 0) return Invalid("the rejoin's Save has no timing");
        if (s.streams == 0) return Invalid("no fan-out stream to the bystander ran after the rejoin's Save was cut");
        const double alone = static_cast<double>(a.ms) / static_cast<double>(a.bytes);
        const double loaded = static_cast<double>(b.ms) / static_cast<double>(b.bytes);
        const double ratio = loaded / alone;
        const char* const word = ratio <= kRule ? "holds" : "is broken";
        if (measure)
            Fact("MEASURE share.ratio = %.2f (alone %lld ms for %u B, loaded %lld ms for %u B, fan-out streams %d)", ratio,
                 static_cast<long long>(a.ms), a.bytes, static_cast<long long>(b.ms), b.bytes, s.streams);
        if (ratio <= kRule)
            Pass("share: the 20%% rule %s: ratio %.2f (alone %lld ms for %u B, with %d fan-out streams %lld ms for %u B)",
                 word, ratio, static_cast<long long>(a.ms), a.bytes, s.streams, static_cast<long long>(b.ms), b.bytes);
        else
            Fail("share: the 20%% rule %s: ratio %.2f (alone %lld ms for %u B, with %d fan-out streams %lld ms for %u B)",
                 word, ratio, static_cast<long long>(a.ms), a.bytes, s.streams, static_cast<long long>(b.ms), b.bytes);
        return;
    }
    }
}

void ShareReset() { g_sh = State{}; }

}  // namespace coop::dev::content_proof::detail
