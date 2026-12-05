// coop/dev/content_proof_share.cpp -- the share leg of the content drill (see coop/dev/content_proof.h): a MEASURE of what a board
// fan-out costs a joiner's Save, on ONE client's two joins. Client 2's first join has no fan-out running (its Save is the baseline);
// the host then inks four boards and moves their revisions every couple of seconds, and tells client 2, which says so in its own
// log (the rig's rejoin marker); the rig kills it and relaunches it, and its REJOIN's Save runs under the fan-out. The verdict is
// the 20% rule of the sheet (section 7): the rejoin's rate of bytes over milliseconds within 1.2 times the first join's. It
// prints the share constant it ran with (bulk_share.h), and says INVALID when no fan-out stream ran against the rejoin's Save.

#include "content_proof_detail.h"

#include "coop/net/bulk/bulk_share.h"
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

struct Sent {
    bool have = false;
    uint32_t bytes = 0;
    int64_t ms = 0;
};
Sent g_sent[coop::players::kMaxPeers];

void OnSent(int slot, uint32_t bytes, int64_t ms) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_sent[slot] = Sent{true, bytes, ms};
}

struct State {
    int st = 0, frames = 0;
    uint64_t nextBump = 0;
    int streams = 0;       // the fan-out streams to the bystander since the rejoin's Save was cut
    bool cut = false;
    Sent base;             // the joiner's first Save, with no fan-out running
};
State g_sh;

}  // namespace

void ShareArm() {
    if (CurrentLeg() == Leg::Share) coop::save_transfer::dev::SetSentObserver(&OnSent);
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
    switch (s.st) {
    case 0: {
        const Sent a = g_sent[kJoiner];
        if (!a.have || a.ms <= 0 || a.bytes == 0) return Invalid("no baseline: the joiner's first Save timing line never came");
        for (int k = 0; k < kBoards; ++k)
            if (!InkMany(k, kInkRows)) return Invalid("a board did not take the heavy ink: %s", InkWhy());
        s.base = a;
        g_sent[kJoiner] = Sent{};   // the next Save timing of this slot is the rejoin's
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
        if (!b.have) return;
        const Sent& a = s.base;
        if (b.ms <= 0 || b.bytes == 0) return Invalid("the rejoin's Save has no timing");
        if (s.streams == 0) return Invalid("no fan-out stream to the bystander ran after the rejoin's Save was cut");
        const double alone = static_cast<double>(a.ms) / static_cast<double>(a.bytes);
        const double loaded = static_cast<double>(b.ms) / static_cast<double>(b.bytes);
        const double ratio = loaded / alone;
        const char* const word = ratio <= kRule ? "holds" : "is broken";
        if (ratio <= kRule)
            Pass("share: the 20%% rule %s: ratio %.2f (alone %lld ms for %u B, with %d fan-out streams %lld ms for %u B); picture share constant %.2f",
                 word, ratio, static_cast<long long>(a.ms), a.bytes, s.streams, static_cast<long long>(b.ms), b.bytes,
                 coop::net::bulk::kPictureShareOfDelivery);
        else
            Fail("share: the 20%% rule %s: ratio %.2f (alone %lld ms for %u B, with %d fan-out streams %lld ms for %u B); picture share constant %.2f",
                 word, ratio, static_cast<long long>(a.ms), a.bytes, s.streams, static_cast<long long>(b.ms), b.bytes,
                 coop::net::bulk::kPictureShareOfDelivery);
        return;
    }
    }
}

void ShareReset() { g_sh = State{}; }

}  // namespace coop::dev::content_proof::detail
