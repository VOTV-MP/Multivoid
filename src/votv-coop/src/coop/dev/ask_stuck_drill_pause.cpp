// coop/dev/ask_stuck_drill_pause.cpp -- the ask-stuck drill's arms of the waiting rows: do the saved signals or mails
// that wait in an unsettled lane stop the session from taking anything? The guest takes its baseline crowbar; then one
// peer holds the lane's incoming rows (coop/dev/row_pen_hold) and the other makes rows by the game's own append. Once
// 256 wait in the held lane the guest takes four crowbars in turn. A take not answered is a FAIL, said by the guest at
// once, since a lane that stops the receive lets nothing from the host reach it. Four granted, the hold let go and no
// row left waiting is a PASS. `pause_signals`, `pause_mails`: the guest holds, the host makes 300 rows, the guest
// judges. `pause_host`: the host holds its signal lane, the guest makes 257 (the last two one row twice) and judges its
// takes; the host says PASS.

#include "ask_stuck_drill_detail.h"

#include "coop/dev/row_pen_hold.h"
#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/world/email_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

namespace Hold = coop::dev::row_pen_hold;

constexpr size_t kPauseRows = 256;     // the waiting rows at which a lane says why they wait
constexpr int kHostRows = 300;         // made by the host under the guest's hold
constexpr int kGuestRows = 257;        // made by the guest under the host's hold
constexpr uint64_t kRowEveryMs = 63;   // under 16 a second

bool HostHolds() { return CurrentArm() == Arm::PauseHost; }
Hold::Lane HeldLane() { return CurrentArm() == Arm::PauseMails ? Hold::Lane::Mails : Hold::Lane::Signals; }
// The rows waiting in this peer's held lane.
size_t Waiting() {
    return CurrentArm() == Arm::PauseMails ? coop::email_sync::WaitingRows() : coop::signal_sync::WaitingRows();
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
    // The guest's last two are one row twice: equal in everything the lane hashes.
    if (HostHolds() && n == kGuestRows) n = kGuestRows - 1;
    const char* const why = CurrentArm() == Arm::PauseMails ? MakeMail(n) : MakeSignal(n);
    if (!why) ++g_rows;
    return why;
}

// ---- the host's steps ----
enum class Host { Setup, Publish, Baseline, BaselineGone, HeldWord, Making, Waiting, Judging, Drain, Over };

Host g_host = Host::Setup;
uint64_t g_since = 0;                    // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kSlots];    // the crowbars, at their own indices
uint32_t g_eid[kSlots] = {};
size_t g_said = 0;                       // the rows waiting when the guest was told to press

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
            // pause_host alone: all four granted, and the word came through the held lane's host.
            Hold::Set(HeldLane(), false);
            Go(Host::Drain);
        }
    }
}

// ---- the guest's steps ----
enum class Guest { Words, Bind, Asking, WaitGo, Making, WaitPress, Rows, Drain, Done };

Guest g_guest = Guest::Words;
uint64_t g_guestSince = 0;
uint32_t g_guestEid[kSlots] = {};
int g_index = 0;               // the crowbar under way: 1 is the baseline, take n is crowbar n + 1
size_t g_hostWaits = 0;        // pause_host: the rows the host said wait in its lane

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
    if (HostHolds()) {
        Send(Word::AsksDone);
        return GuestGo(Guest::Done);
    }
    Hold::Set(HeldLane(), false);
    GuestGo(Guest::Drain);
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
    case Host::Drain:
        if (Waiting() == 0) {
            char text[128];
            std::snprintf(text, sizeof(text), "HELD on the host, %zu rows waited, asks=GGGG, no row waits", g_said);
            return Verdict(true, text);
        }
        if (Late()) Invalid(Miss::RowsStayed);
        return;
    case Host::Judging:   // no bound here: the guest bounds each of its steps and says the verdict
    case Host::Over:
        return;
    }
}

void PauseGuestTick(coop::net::Session&) {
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
    case Guest::Drain:
        if (Waiting() == 0) {
            return GuestVerdict(true, "HELD on the guest, asks=GGGG, no row waits");
        }
        if (GuestLate()) GuestUnmeasured(Miss::RowsStayed);
        return;
    case Guest::Done:
        return;
    }
}

void PauseLetGo() {
    Hold::Set(Hold::Lane::Signals, false);
    Hold::Set(Hold::Lane::Mails, false);
}

void PauseReset() {
    g_rows = 0;
    g_nextRowMs = 0;
    g_host = Host::Setup;
    g_since = 0;
    for (auto& p : g_prop) p.Set(nullptr);
    for (auto& e : g_eid) e = 0;
    g_said = 0;
    g_guest = Guest::Words;
    g_guestSince = 0;
    for (auto& e : g_guestEid) e = 0;
    g_index = 0;
    g_hostWaits = 0;
}

}  // namespace coop::dev::ask_stuck_drill::detail
