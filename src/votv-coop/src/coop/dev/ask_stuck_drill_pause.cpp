// coop/dev/ask_stuck_drill_pause.cpp -- the ask-stuck drill's arms of the waiting rows: do the saved signals or mails
// that wait in an unsettled lane stop the session from taking anything, and do they all go in after? The guest takes
// its baseline crowbar; then one peer holds the lane's incoming rows (coop/dev/row_pen_hold) and the other makes rows
// by the game's own append, the last two one row twice. Once 256 wait in the held lane the guest takes four crowbars in
// turn. A take not answered is a FAIL, said by the guest at once, since a lane that stops the receive lets nothing from
// the host reach it.
// `pause_signals`, `pause_mails`: the guest holds, the host makes 300 rows. After its takes the guest waits for all of
// them, has the host delete row 1 and one of the two rows 299, waits until the deletes wait too and lets go. PASS when
// nothing waits and rows 2..299 stand here once each.
// `pause_host`: the host holds its signal lane, the guest makes 257. The 257th is past what the pen holds of one
// player, so the host has the guest delete it; the guest then leaves, and the host lets go alone and says PASS when
// rows 1..256 stand there once each.

#include "ask_stuck_drill_detail.h"

#include "coop/dev/row_pen_hold.h"
#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"
#include "coop/world/email_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/desk/saved_signals.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

namespace Hold = coop::dev::row_pen_hold;

constexpr size_t kPauseRows = 256;     // the waiting rows at which a lane says why they wait
constexpr int kHostRows = 300;         // made by the host under the guest's hold
constexpr int kGuestRows = 257;        // made by the guest under the host's hold
constexpr uint64_t kRowEveryMs = 63;   // under 16 a second

bool HostHolds() { return CurrentArm() == Arm::PauseHost; }
bool Mails() { return CurrentArm() == Arm::PauseMails; }
Hold::Lane HeldLane() { return Mails() ? Hold::Lane::Mails : Hold::Lane::Signals; }
// The rows and deletes waiting in this peer's held lane, and the deletes it holds for a row that has not come.
size_t Waiting() { return Mails() ? coop::email_sync::WaitingRows() : coop::signal_sync::WaitingRows(); }
size_t Held() { return Mails() ? coop::email_sync::HeldDeletes() : coop::signal_sync::HeldDeletes(); }

// The drill's rows standing here against rows first..last, each once: `wrong` is the first n that is otherwise, `how`
// what is wrong with it; 0 when none is.
struct Standing {
    size_t rows = 0;
    int wrong = 0;
    const char* how = "";
};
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

// ---- the rows, made by the peer that does not hold ----
int g_rows = 0;
uint64_t g_nextRowMs = 0;

// At most one row a call, kRowEveryMs apart, so no poll of the maker's lane reads a batch as a save's load. Null while
// it goes well, else why the game took no row.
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

// ---- the host's steps ----
enum class Host { Setup, Publish, Baseline, BaselineGone, HeldWord, Making, Waiting, Judging, Leaving, Drain, Over };

Host g_host = Host::Setup;
uint64_t g_since = 0;                    // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kSlots];    // the crowbars, at their own indices
uint32_t g_eid[kSlots] = {};
size_t g_said = 0;                       // the rows waiting when the guest was told to press
bool g_guestGone = false;                // pause_host: the guest's leave has been torn down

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
                // The guest has its takes and its rows: it leaves, and the host lets go alone.
                Send(Word::Leave);
                Go(Host::Leaving);
            } else if (!DeleteRow(Mails(), 1) || !DeleteRow(Mails(), kHostRows - 1)) {
                InvalidHere(Miss::RowNotDeleted);
            } else {
                Fact("host: deleted row 1 and one of the two rows %d", kHostRows - 1);
            }
        }
    }
}

// ---- the guest's steps ----
enum class Guest {
    Words, Bind, Asking, WaitGo, Making, WaitPress,
    Rows,                        // the guest's lane holds: waiting for 256 rows
    AllIn, DeletesIn, Drain,     // then for all of them, for the host's two deletes, and for nothing to wait
    TakenBack, WaitLeave,        // pause_host: the refused row's delete, then the host's word to leave
    Done,
};

Guest g_guest = Guest::Words;
uint64_t g_guestSince = 0;
uint32_t g_guestEid[kSlots] = {};
int g_index = 0;               // the crowbar under way: 1 is the baseline, take n is crowbar n + 1
size_t g_hostWaits = 0;        // pause_host: the rows the host said wait in its lane
int32_t g_countSeen = -1;      // pause_host: the saved signals here when the drill's rows were last read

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

// The host's Go: in pause_host its lane is held already; else this guest holds its own and says so.
void Start() {
    if (HostHolds()) return GuestGo(Guest::Making);
    Hold::Set(HeldLane(), true);
    Send(Word::PauseHeld);
    GuestGo(Guest::Rows);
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
        if (g_rows < kHostRows) return;
        Fact("host: %d rows made", g_rows);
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
        Hold::Set(HeldLane(), false);
        Fact("host: the guest left, %zu rows wait", Waiting());
        return Go(Host::Drain);
    case Host::Drain: {
        if (Waiting() != 0) {
            if (Late()) Invalid(Miss::RowsStayed);
            return;
        }
        const Standing s = ReadStanding(1, kGuestRows - 1);
        char wrong[48] = "", text[160];
        if (s.wrong) std::snprintf(wrong, sizeof(wrong), " n=%d %s,", s.wrong, s.how);
        std::snprintf(text, sizeof(text), "HELD on the host, %zu rows waited, asks=GGGG, the guest left,%s %zu rows here",
                      g_said, wrong, s.rows);
        return Verdict(!s.wrong, text);
    }
    case Host::Judging:   // no bound here: the guest bounds each of its steps and says the verdict
    case Host::Over:
        return;
    }
}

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
        if (g_rows < kGuestRows) return;
        Fact("guest: %d rows made", g_rows);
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
            g_guest = Guest::Done;
            Fact("guest: leaving the session, for the host to let its rows go alone");
            coop::net_pump::LeaveToMainMenu(session, "ask-stuck drill: the guest leaves the host of the waiting rows");
            return;
        }
        if (GuestLate()) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Done:
        return;
    }
}

void PauseLetGo() {
    Hold::Set(Hold::Lane::Signals, false);
    Hold::Set(Hold::Lane::Mails, false);
}

bool PauseGuestGone() {
    if (g_host != Host::Leaving) return false;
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
    g_guest = Guest::Words;
    g_guestSince = 0;
    for (auto& e : g_guestEid) e = 0;
    g_index = 0;
    g_hostWaits = 0;
    g_countSeen = -1;
}

}  // namespace coop::dev::ask_stuck_drill::detail
