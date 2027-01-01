// coop/dev/ask_stuck_drill_pause.cpp -- the ask-stuck drill's arms of the waiting rows: do the saved signals or mails
// that wait in an unsettled lane stop the session from taking anything, and do they all go in after? The guest takes
// its baseline crowbar; then one peer holds the lane's incoming rows (coop/dev/row_pen_hold) and the other makes rows
// by the game's own append, the last two one row twice. Once 256 wait in the held lane the guest takes four crowbars in
// turn. A take not answered is a FAIL, said by the guest at once, since a lane that stops the receive lets nothing from
// the host reach it. `pause_signals`, `pause_mails`: the guest holds, the host makes 300 rows. After its takes the
// guest waits for all of them, has the host delete row 1 and one of the two rows 299, waits until the deletes wait too
// and lets go. PASS when nothing waits and rows 2..299 stand here once each.
// `pause_host`: the host holds its signal lane, the guest makes 257. The 257th is past what the pen holds of one
// player, so the host has the guest delete it; the guest then leaves, and the host lets go alone and says PASS when
// rows 1..256 stand there once each.
// `pause_rejoin`: as `pause_host`, but the guest joins the host again while the rows wait, and the lane must forward
// them to it. Once rows 1..256 stand on the guest the host lets go, and after its lane's next poll the guest reads them
// once more. PASS when both lists are rows 1..256 once each.
// The host's steps and what both halves share are here; the guest's steps are ask_stuck_drill_pause_guest.cpp.

#include "ask_stuck_drill_pause.h"

#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/world/email_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

namespace pause {

namespace {

constexpr uint64_t kRowEveryMs = 63;   // under 16 a second
int g_rows = 0;
uint64_t g_nextRowMs = 0;

}  // namespace

bool Rejoins() { return CurrentArm() == Arm::PauseRejoin; }
bool HostHolds() { return CurrentArm() == Arm::PauseHost || Rejoins(); }
bool Mails() { return CurrentArm() == Arm::PauseMails; }
Hold::Lane HeldLane() { return Mails() ? Hold::Lane::Mails : Hold::Lane::Signals; }
size_t Waiting() { return Mails() ? coop::email_sync::WaitingRows() : coop::signal_sync::WaitingRows(); }
size_t Held() { return Mails() ? coop::email_sync::HeldDeletes() : coop::signal_sync::HeldDeletes(); }

Standing ReadStanding(int first, int last) {
    std::vector<int> byN(kHostRows + 1);
    Standing s;
    s.rows = RowsHere(Mails(), byN);
    for (int n = 1; n <= kHostRows; ++n) {
        if (byN[n] == (n >= first && n <= last ? 1 : 0)) continue;
        s.wrong = n;
        s.how = byN[n] == 0 ? "missing" : byN[n] > 1 ? "doubled" : "not taken out";
        break;
    }
    return s;
}

const char* MakeNext() {
    if (Now() < g_nextRowMs) return nullptr;
    g_nextRowMs = Now() + kRowEveryMs;
    int n = g_rows + 1;
    // The maker's last two are one row twice: equal in everything the lane hashes.
    if (n == (HostHolds() ? kGuestRows : kHostRows)) --n;
    const char* const why = Mails() ? MakeMail(n) : MakeSignal(n);
    if (!why) ++g_rows;
    return why;
}

int RowsMade() { return g_rows; }

}  // namespace pause

namespace {

using namespace pause;

// ---- the host's steps ----
enum class Host {
    Setup, Publish, Baseline, BaselineGone, HeldWord, Making, Waiting, Judging, Leaving, Drain, Over,
    Rejoin,       // pause_rejoin: the guest has left, the rows wait for it to join again
    FirstLook,    // the lines went to it; its word that the rows stand
    Polled,       // the host has let go and read its own rows: its lane's next poll
    SecondLook,   // the guest's word after its second read
};

Host g_host = Host::Setup;
uint64_t g_since = 0;                    // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kSlots];    // the crowbars, at their own indices
uint32_t g_eid[kSlots] = {};
size_t g_said = 0;                       // the rows waiting when the guest was told to press
bool g_guestGone = false;                // the guest's leave has been torn down
size_t g_forwardedBefore = 0;            // pause_rejoin: the lane's forwarded lines before the guest left
uint64_t g_pollsBefore = 0;              // pause_rejoin: the lane's polls when the host had read its rows
size_t g_guestRows = 0;                  // pause_rejoin: the rows the guest said stand there
bool g_guestRead = false;                // pause_rejoin: its second read is in

void Go(Host next) {
    g_host = next;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

void Setup(coop::net::Session& session) {
    ue_wrap::FVector me{}, guest{};
    if (!GuestStands(session, me, guest)) {
        if (Late(kJoinBoundMs)) Invalid(Miss::GuestNeverReady);
        return;
    }
    for (int i = 1; i <= kProps; ++i) {
        g_prop[i].Set(SpawnCrowbar(me, guest, i));
        if (!g_prop[i].Get()) return Invalid(Miss::Spawn);
    }
    Fact("host: arm %s, %d crowbars in front of the guest", ArmName(CurrentArm()), kProps);
    Go(Host::Publish);
}

void Publish() {
    for (int i = 1; i <= kProps; ++i) {
        g_eid[i] = EidOf(g_prop[i].Get());
        if (!g_eid[i]) {
            if (Late()) Invalid(Miss::NoEid);
            return;
        }
    }
    for (int i = 1; i <= kProps; ++i) SendPair(Word::PropLow, i, g_eid[i]);
    Send(Word::Prepare);
    Go(Host::Baseline);
}

void HostWords() {
    Word w{};
    uint32_t a = 0;
    while (!Over() && NextWord(w, a)) {
        if (w == Word::PauseSaid) {
            g_host = Host::Over;
        } else if (w == Word::Baseline && g_host == Host::Baseline) {
            if (static_cast<End>(a) != End::Granted) Invalid(Miss::Baseline);
            else Go(Host::BaselineGone);
        } else if (w == Word::PauseHeld && g_host == Host::HeldWord) {
            Go(Host::Making);
        } else if (w == Word::AskEnd) {
            Fact("host: ask %u -> %c after %u ms", a >> 20, Letter(static_cast<End>((a >> 16) & 0xFu)), a & 0xFFFFu);
        } else if (w == Word::AsksDone && g_host == Host::Judging) {
            if (HostHolds()) {
                // The guest has its takes and its rows: it leaves.
                if (Rejoins()) g_forwardedBefore = coop::signal_sync::LinesForwarded();
                Send(Word::Leave);
                Go(Host::Leaving);
            } else if (!DeleteRow(Mails(), 1) || !DeleteRow(Mails(), kHostRows - 1)) {
                InvalidHere(Miss::RowNotDeleted);
            } else {
                Fact("host: deleted row 1 and one of the two rows %d", kHostRows - 1);
            }
        } else if (w == Word::RejoinRows && g_host == Host::FirstLook) {
            g_guestRows = a;
            Fact("host: the guest has its %zu rows; the lane lets go", g_guestRows);
            Hold::Set(HeldLane(), false);
            Go(Host::Drain);
        } else if (w == Word::RejoinRead && g_host == Host::SecondLook) {
            g_guestRows = a;
            g_guestRead = true;
        }
    }
}

// pause_rejoin, the guest's world announced again. The world-ready answer forwards the pen's lines in the call that
// marks the slot ready, so a lane that has not sent as many as waited never will.
void Rejoined(coop::net::Session& session) {
    if (!session.IsSlotWorldReady(kGuestSlot)) {
        if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
        return;
    }
    const size_t sent = coop::signal_sync::LinesForwarded() - g_forwardedBefore;
    Fact("host: the guest joined again; the lane forwarded %zu lines, %zu rows wait", sent, Waiting());
    if (sent < g_said) {
        char text[160];
        std::snprintf(text, sizeof(text), "HELD on the host, %zu rows waited, the lines were not forwarded, %zu sent",
                      g_said, sent);
        return Verdict(false, text);
    }
    Send(Word::RowsForwarded);
    Go(Host::FirstLook);
}

// pause_rejoin: the arm's verdict on the host's own list, with the rows the guest said it has.
void CameBack(const Standing& s) {
    char wrong[48] = "", text[200];
    if (s.wrong) std::snprintf(wrong, sizeof(wrong), " n=%d %s,", s.wrong, s.how);
    std::snprintf(text, sizeof(text),
                  "HELD on the host, %zu rows waited, asks=GGGG, the guest came back with %zu rows,%s %zu rows here",
                  g_said, g_guestRows, wrong, s.rows);
    Verdict(!s.wrong, text);
}

// The held rows are in: the host's own list is judged, in `pause_rejoin` ahead of the guest's second read.
void Drained() {
    if (Waiting() != 0) {
        if (Late()) Invalid(Miss::RowsStayed);
        return;
    }
    const Standing s = ReadStanding(1, kGuestRows - 1);
    if (!Rejoins()) {
        char wrong[48] = "", text[160];
        if (s.wrong) std::snprintf(wrong, sizeof(wrong), " n=%d %s,", s.wrong, s.how);
        std::snprintf(text, sizeof(text),
                      "HELD on the host, %zu rows waited, asks=GGGG, the guest left,%s %zu rows here", g_said, wrong,
                      s.rows);
        return Verdict(!s.wrong, text);
    }
    if (s.wrong) return CameBack(s);
    g_pollsBefore = coop::signal_sync::PollsSent();
    Go(Host::Polled);
}

// The guest's second read is in: the host reads once more, since what the guest's lane sent is ahead of its word.
void JudgeRejoin() {
    if (Waiting() != 0) {
        if (Late()) Invalid(Miss::RowsStayed);
        return;
    }
    CameBack(ReadStanding(1, kGuestRows - 1));
}

}  // namespace

void PauseHostTick(coop::net::Session& session) {
    HostWords();
    if (Over()) return;
    switch (g_host) {
    case Host::Setup:
        if (!g_since) g_since = Now();
        return Setup(session);
    case Host::Publish: return Publish();
    case Host::Baseline:
    case Host::HeldWord:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
    case Host::BaselineGone:
        // The guest's commit is ahead of its report on the lane; the host's crowbar goes with it.
        if (CopyOf(g_eid[1])) {
            if (Late()) Invalid(Miss::BaselineLeft);
            return;
        }
        if (HostHolds()) Hold::Set(HeldLane(), true);
        Send(Word::Go);
        return Go(HostHolds() ? Host::Waiting : Host::HeldWord);
    case Host::Making: {
        if (const char* const why = MakeNext()) return InvalidHere(Miss::RowRefused, why);
        if (RowsMade() < kHostRows) return;
        Fact("host: %d rows made", RowsMade());
        return Go(Host::Judging);
    }
    case Host::Waiting:
        if (Waiting() >= kPauseRows) {
            g_said = Waiting();
            Fact("host: %zu rows wait in the held lane; the guest is told to press", g_said);
            Send(Word::PausePress, static_cast<uint32_t>(g_said));
            return Go(Host::Judging);
        }
        if (Late(kRowsBoundMs)) {
            char why[48];
            std::snprintf(why, sizeof(why), "%zu waited on the host", Waiting());
            InvalidHere(Miss::RowsNeverWaited, why);
        }
        return;
    case Host::Leaving:
        if (!g_guestGone) {
            if (Late()) Invalid(Miss::GuestSilent);
            return;
        }
        // The last guest's teardown ran whole, in one call, before this tick: the lane's pen is what it left.
        if (Rejoins()) {
            Fact("host: the guest left, %zu rows wait; it is to join again", Waiting());
            return Go(Host::Rejoin);
        }
        Hold::Set(HeldLane(), false);
        Fact("host: the guest left, %zu rows wait", Waiting());
        return Go(Host::Drain);
    case Host::Rejoin: return Rejoined(session);
    case Host::Drain: return Drained();
    case Host::Polled:
        // The word goes behind whatever the poll after the let-go put on the wire.
        if (!session.IsSlotWorldReady(kGuestSlot)) return Invalid(Miss::GuestSilent);
        if (coop::signal_sync::PollsSent() == g_pollsBefore) {
            if (Late()) Invalid(Miss::NoPoll);
            return;
        }
        Send(Word::ReadAgain);
        return Go(Host::SecondLook);
    case Host::FirstLook:   // the guest bounds its own steps here and below; a guest gone again is not measured
        if (!session.IsSlotWorldReady(kGuestSlot)) Invalid(Miss::GuestSilent);
        return;
    case Host::SecondLook:
        if (g_guestRead) return JudgeRejoin();
        if (!session.IsSlotWorldReady(kGuestSlot)) Invalid(Miss::GuestSilent);
        return;
    case Host::Judging:   // no bound here: the guest bounds each of its steps and says the verdict
    case Host::Over:
        return;
    }
}

void PauseLetGo() {
    Hold::Set(Hold::Lane::Signals, false);
    Hold::Set(Hold::Lane::Mails, false);
}

bool PauseGuestGone() {
    // pause_rejoin past the leave: an edge (a dial that failed, the guest gone again) keeps the steps and the hold, and
    // the steps judge it.
    const bool past = Rejoins() && (g_host == Host::Rejoin || g_host == Host::FirstLook || g_host == Host::Drain ||
                                    g_host == Host::Polled || g_host == Host::SecondLook);
    if (g_host != Host::Leaving && !past) return false;
    g_guestGone = true;
    return true;
}

void PauseReset() {
    g_rows = 0;
    g_nextRowMs = 0;
    g_host = Host::Setup;
    g_since = 0;
    for (auto& p : g_prop) p.Set(nullptr);
    for (auto& e : g_eid) e = 0;
    g_said = 0;
    g_guestGone = false;
    g_forwardedBefore = 0;
    g_pollsBefore = 0;
    g_guestRows = 0;
    g_guestRead = false;
    ResetGuestSteps();
}

}  // namespace coop::dev::ask_stuck_drill::detail
