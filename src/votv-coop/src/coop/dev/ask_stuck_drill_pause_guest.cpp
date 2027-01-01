// coop/dev/ask_stuck_drill_pause_guest.cpp -- the guest's steps of the arms of the waiting rows: it takes its crowbars,
// under its own hold or the host's, and says how each take ended; it makes the rows the host's held lane keeps; and in
// `pause_rejoin` it leaves, joins the same host again from the menu and reads the rows that lane forwards to it, the
// last time behind the host's word and a poll of its own lane. The arms and the host's steps:
// ask_stuck_drill_pause.cpp.

#include "ask_stuck_drill_pause.h"

#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/desk/saved_signals.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

using namespace pause;

enum class Guest {
    Words, Bind, Asking, WaitGo, Making, WaitPress,
    Rows,                        // the guest's lane holds: waiting for 256 rows
    AllIn, DeletesIn, Drain,     // then for all of them, for the host's two deletes, and for nothing to wait
    TakenBack, WaitLeave,        // the host's holds: the refused row's delete, then the host's word to leave
    Leaving, Dialling,           // pause_rejoin: until its own session has ended, then the host is dialled
    Looking,                     // joined again: the rows the host's lane forwards
    Looked, Reading,             // the host's word to read once more, then the next poll of its own lane
    Done,
};

Guest g_guest = Guest::Words;
uint64_t g_guestSince = 0;
uint32_t g_guestEid[kSlots] = {};
int g_index = 0;               // the crowbar under way: 1 is the baseline, take n is crowbar n + 1
size_t g_hostWaits = 0;        // the host holds: the rows it said wait in its lane
int32_t g_countSeen = -1;      // the host holds: the saved signals here when the drill's rows were last read
bool g_looked = false;         // pause_rejoin: the first look after the join is said
bool g_allSent = false;        // pause_rejoin: the host's word behind the forwarded lines is here
bool g_readAsked = false;      // pause_rejoin: the host's word to read once more is here
uint64_t g_polls = 0;          // pause_rejoin: this lane's polls when that read began to wait
uint64_t g_nextDialMs = 0;
int g_dials = 0;

void GuestGo(Guest next) {
    g_guest = next;
    g_guestSince = Now();
}

bool GuestLate(uint64_t bound = kBoundMs) { return g_guestSince && Now() - g_guestSince > bound; }

// The guest's own end of the arm: said here, since under a hold the other peer may hear nothing; the word ends the
// host's steps when it can.
void GuestVerdict(bool pass, const char* text) {
    g_guest = Guest::Done;
    Verdict(pass, text);
    Send(Word::PauseSaid);
}

void GuestUnmeasured(Miss what, const char* why = nullptr) {
    g_guest = Guest::Done;
    InvalidHere(what, why);
    Send(Word::PauseSaid);
}

void Press(int index) {
    g_index = index;
    const Miss miss = TakePress(g_guestEid[index], false);
    if (miss != Miss::None) return GuestUnmeasured(miss);
    GuestGo(Guest::Asking);
}

// The rows that wait in the held lane, on whichever peer holds it.
size_t RowsWaiting() { return HostHolds() ? g_hostWaits : Waiting(); }

void Finish(const Ended& e) {
    char how[64];
    DescribeEnd(e, how, sizeof(how));
    Fact("guest: ask %d eid %u -> %s after %llu ms, %zu rows wait", g_index, g_guestEid[g_index], how,
         static_cast<unsigned long long>(e.ms), RowsWaiting());
    if (g_index == 1) {
        Send(Word::Baseline, static_cast<uint32_t>(e.end));
        return GuestGo(Guest::WaitGo);
    }
    Send(Word::AskEnd, AskEndArg(g_index, e.end, e.ms));
    const int take = g_index - 1;
    char text[128];
    if (e.end == End::Waited) {
        std::snprintf(text, sizeof(text), "HELD on the %s, %zu rows wait, take %d not answered",
                      HostHolds() ? "host" : "guest", RowsWaiting(), take);
        return GuestVerdict(false, text);
    }
    if (e.end != End::Granted) {
        std::snprintf(text, sizeof(text), "take %d ended %c, %s", take, Letter(e.end), how);
        return GuestUnmeasured(Miss::OddEnd, text);
    }
    if (g_index < kLastAsk) return Press(g_index + 1);
    GuestGo(HostHolds() ? Guest::TakenBack : Guest::AllIn);
}

// A wait for `want` lines in the held lane, past its bound: said with how many came.
void RowsShort(size_t want) {
    if (!GuestLate()) return;
    char why[64];
    std::snprintf(why, sizeof(why), "%zu of %zu waited on the guest", Waiting(), want);
    GuestUnmeasured(Miss::RowsNeverWaited, why);
}

// The host's Go: where the host holds, its lane is held already; else this guest holds its own and says so.
void Start() {
    if (HostHolds()) return GuestGo(Guest::Making);
    Hold::Set(HeldLane(), true);
    Send(Word::PauseHeld);
    GuestGo(Guest::Rows);
}

// pause_rejoin: a list that is wrong here and can change no more.
void CameBackWrong(const Standing& s) {
    char text[200];
    std::snprintf(text, sizeof(text),
                  "HELD on the host, %zu rows waited, asks=GGGG, the guest came back with %zu rows, n=%d %s there",
                  g_hostWaits, s.rows, s.wrong, s.how);
    GuestVerdict(false, text);
}

}  // namespace

void PauseGuestTick(coop::net::Session& session) {
    Word w{};
    uint32_t a = 0;
    switch (g_guest) {
    case Guest::Words:
        if (!g_guestSince) g_guestSince = Now();
        while (NextWord(w, a)) {
            if (ReadPair(Word::PropLow, w, a, g_guestEid)) continue;
            if (w == Word::Prepare) return GuestGo(Guest::Bind);
        }
        if (GuestLate(kJoinBoundMs)) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Bind: {
        bool stands = GuestWorldStands();
        for (int i = 1; stands && i <= kProps; ++i) stands = CopyTakeable(g_guestEid[i], false);
        if (!stands) {
            if (GuestLate()) GuestUnmeasured(Miss::NoCopy);
            return;
        }
        return Press(1);
    }
    case Guest::Asking: {
        Ended e;
        Miss miss{};
        if (!TakePoll(e, miss)) {
            if (GuestLate()) GuestUnmeasured(Miss::AskNeverClosed);
            return;
        }
        if (miss != Miss::None) return GuestUnmeasured(miss);
        return Finish(e);
    }
    case Guest::WaitGo:
        while (NextWord(w, a)) {
            if (w == Word::Go) return Start();
        }
        if (GuestLate()) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Making:
        if (const char* const why = MakeNext()) return GuestUnmeasured(Miss::RowRefused, why);
        if (RowsMade() < kGuestRows) return;
        Fact("guest: %d rows made", RowsMade());
        return GuestGo(Guest::WaitPress);
    case Guest::WaitPress:
        while (NextWord(w, a)) {
            if (w != Word::PausePress) continue;
            g_hostWaits = a;
            return Press(kFirstAsk);
        }
        // Past the host's own bound on its waiting rows, which speaks first.
        if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Rows:
        if (Waiting() >= kPauseRows) {
            Fact("guest: %zu rows wait in the held lane", Waiting());
            return Press(kFirstAsk);
        }
        if (GuestLate(kRowsBoundMs)) {
            char why[48];
            std::snprintf(why, sizeof(why), "%zu waited on the guest", Waiting());
            GuestUnmeasured(Miss::RowsNeverWaited, why);
        }
        return;
    case Guest::AllIn:
        // Every row made has arrived, so the host's lane has sent each one and will tell its delete.
        if (Waiting() != kHostRows) return RowsShort(kHostRows);
        Send(Word::AsksDone);
        return GuestGo(Guest::DeletesIn);
    case Guest::DeletesIn:
        if (Waiting() != kHostRows + 2) return RowsShort(kHostRows + 2);
        Fact("guest: %zu rows and deletes wait in the held lane", Waiting());
        Hold::Set(HeldLane(), false);
        return GuestGo(Guest::Drain);
    case Guest::Drain: {
        if (Waiting() != 0 || Held() != 0) {
            if (GuestLate()) GuestUnmeasured(Miss::RowsStayed);
            return;
        }
        const Standing s = ReadStanding(2, kHostRows - 1);
        char wrong[48] = "", text[160];
        if (s.wrong) std::snprintf(wrong, sizeof(wrong), ", n=%d %s", s.wrong, s.how);
        std::snprintf(text, sizeof(text), "HELD on the guest, asks=GGGG, no row waits, %zu rows here%s", s.rows, wrong);
        return GuestVerdict(!s.wrong, text);
    }
    case Guest::TakenBack: {
        // The rows are read when their count changes: the host's delete of the refused row is the change waited for.
        const int32_t count = ue_wrap::saved_signals::Count();
        if (count != g_countSeen) {
            g_countSeen = count;
            const Standing s = ReadStanding(1, kGuestRows - 1);
            if (!s.wrong) {
                Fact("guest: the refused row was taken back, %zu rows here", s.rows);
                Send(Word::AsksDone);
                return GuestGo(Guest::WaitLeave);
            }
        }
        if (GuestLate()) GuestUnmeasured(Miss::RefusedRowStayed);
        return;
    }
    case Guest::WaitLeave:
        while (NextWord(w, a)) {
            if (w != Word::Leave) continue;
            // Set ahead of the leave: the session's end is torn down inside that call.
            GuestGo(Rejoins() ? Guest::Leaving : Guest::Done);
            Fact("guest: leaving the session, %s",
                 Rejoins() ? "to join the host again while its rows wait" : "for the host to let its rows go alone");
            coop::net_pump::LeaveToMainMenu(session, "ask-stuck drill: the guest leaves the host of the waiting rows");
            return;
        }
        if (GuestLate()) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Dialling:
        // The dial took; the steps go on once this world stands and is announced.
        if (!GuestWorldStands()) {
            if (GuestLate(kJoinBoundMs)) GuestUnmeasured(Miss::NeverJoinedAgain);
            return;
        }
        g_countSeen = -1;
        return GuestGo(Guest::Looking);
    case Guest::Looking: {
        // The host's word is behind every line its lane forwarded: once it is here and nothing waits, the list is
        // final.
        while (NextWord(w, a)) {
            if (w == Word::RowsForwarded) g_allSent = true;
        }
        const bool isFinal = g_allSent && Waiting() == 0;
        const int32_t count = ue_wrap::saved_signals::Count();
        if (count != g_countSeen || isFinal) {
            g_countSeen = count;
            const Standing s = ReadStanding(1, kGuestRows - 1);
            if (!g_looked) {
                g_looked = true;
                Fact("guest: joined the host again, %zu drill rows stood at the first look", s.rows);
            }
            if (!s.wrong) {
                Fact("guest: rows 1..%d stand here once each", kGuestRows - 1);
                Send(Word::RejoinRows, static_cast<uint32_t>(s.rows));
                return GuestGo(Guest::Looked);
            }
            if (isFinal) return CameBackWrong(s);
        }
        if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::RowsNeverCame);
        return;
    }
    case Guest::Looked:
        while (NextWord(w, a)) {
            if (w == Word::ReadAgain) g_readAsked = true;
        }
        if (!g_readAsked || Waiting() != 0) {
            if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::GuestSilent);
            return;
        }
        g_polls = coop::signal_sync::PollsSent();
        return GuestGo(Guest::Reading);
    case Guest::Reading: {
        // What this lane sends goes ahead of this peer's word, so the host reads its list after it.
        if (coop::signal_sync::PollsSent() == g_polls) {
            if (GuestLate()) GuestUnmeasured(Miss::NoPoll);
            return;
        }
        const Standing s = ReadStanding(1, kGuestRows - 1);
        if (s.wrong) return CameBackWrong(s);
        Fact("guest: read once more, %zu rows here", s.rows);
        Send(Word::RejoinRead, static_cast<uint32_t>(s.rows));
        g_guest = Guest::Done;
        return;
    }
    case Guest::Leaving:
    case Guest::Done:
        return;
    }
}

bool PauseGuestRejoins() {
    if (g_guest == Guest::Leaving) GuestGo(Guest::Dialling);   // the end that followed its leave
    return g_guest == Guest::Dialling;
}

void PauseNoSession() {
    if (g_guest != Guest::Dialling) return;
    // One bound over every dial: a failed one ends a session too.
    if (GuestLate(kJoinBoundMs)) {
        g_guest = Guest::Done;
        return InvalidHere(Miss::NeverJoinedAgain);
    }
    DialTheHost(g_nextDialMs, g_dials);
}

namespace pause {

void ResetGuestSteps() {
    g_guest = Guest::Words;
    g_guestSince = 0;
    for (auto& e : g_guestEid) e = 0;
    g_index = 0;
    g_hostWaits = 0;
    g_countSeen = -1;
    g_looked = false;
    g_allSent = false;
    g_readAsked = false;
    g_polls = 0;
    g_nextDialMs = 0;
    g_dials = 0;
}

}  // namespace pause

}  // namespace coop::dev::ask_stuck_drill::detail
