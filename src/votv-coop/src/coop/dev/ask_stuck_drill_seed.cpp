// coop/dev/ask_stuck_drill_seed.cpp -- the ask-stuck drill's seed arm: what is a guest that joins again told of the
// host's saved signals, mails and meadow database (coop/session/join_seed)? No crowbar and no take. The host numbers
// its rows and removes every one ending in 3; an end row, made once all is told, carries the count, and the guest
// judges its own lists when it holds it. Everything goes down one ordered lane, so what it holds then is all of it.
// Leg once: the lists hold 256 signals and 60 mails; the guest leaves and joins again, and rows are made and removed
// from its save's cut until four polls after it is ready, so some are younger than the last poll at the flush.
// Leg owed: the guest's two signals, a removed mail and a meadow row wait on the host; it leaves and joins again, and
// between its cut and its ready the host changes its lists and holds the signals and mails away too (the meadow
// has been away since before it left), so each seed is owed.
// Every step waits on an event; a time bound only says INVALID. The host's steps and the shared names are here, the
// guest's steps and the judge are ask_stuck_drill_seed_guest.cpp.

#include "ask_stuck_drill_seed.h"

#include "coop/dev/row_pen_hold.h"
#include "coop/interactables/meadow_db_sync.h"
#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/session/subsystems.h"
#include "coop/world/email_sync.h"

#include "ue_wrap/desk/meadow_store.h"

#include <cstdio>
#include <utility>

namespace coop::dev::ask_stuck_drill::detail {

namespace seed {

std::wstring FillName(int k) { return L"askstuck_fill_" + std::to_wstring(k); }
std::wstring LegPrefix(int leg) { return L"seed" + std::to_wstring(leg) + L"_"; }
std::wstring NumberedName(int leg, int k) { return LegPrefix(leg) + std::to_wstring(k); }
std::wstring EndName(int leg, int made) { return LegPrefix(leg) + L"end_" + std::to_wstring(made); }
std::wstring GuestName(int j) { return LegPrefix(2) + L"g" + std::to_wstring(j); }

uint64_t Polls(bool mail) { return mail ? coop::email_sync::PollsSent() : coop::signal_sync::PollsSent(); }

}  // namespace seed

namespace {

using namespace seed;
namespace Hold = coop::dev::row_pen_hold;
namespace MDB = coop::meadow_db_sync;
namespace MSR = coop::dev::meadow_selftest_rows;
namespace MS = ue_wrap::meadow_store;

constexpr uint64_t kRowEveryMs = 250;      // leg once: a pace, not a verdict
constexpr uint64_t kPollsAfterReady = 4;
constexpr int kFillSignalsABatch = 64;
constexpr int kFillMailsABatch = 20;       // the mail lane adopts more than 32 new rows in one poll silently

// The steps in order; from Leaving1 on, the host keeps them over its guest's leave.
enum class Host {
    Start, Fill, FillHeld,
    Leaving1, Cut1, Once, OnceTail, OnceJudge,
    BaseTold, GuestActs, Leaving2, Cut2, Away, Lanes, LastPoll, OwedJudge,
    Over,
};

// One list's numbered rows of a leg.
struct Rows {
    bool mail = false;
    int made = 0;
    uint64_t nextMs = 0;      // the pace's next row
    uint64_t madeAt = 0;      // the lane's polls when the last row was made
    uint64_t changedAt = 0;   // and when one was last made or removed
    uint64_t readyAt = 0;     // and when the guest was seen ready
    std::vector<std::pair<int, uint64_t>> due;  // leg once: rows to remove, each with the polls when it was made
};

Host g_host = Host::Start;
uint64_t g_since = 0;                 // the step's start, for its bound
Rows g_rows[2] = {{false}, {true}};
int g_fill[2] = {};                   // the first rows made, signals and mails
uint64_t g_mark[2] = {};              // the polls a step waits past
bool g_ready = false;                 // leg once: the guest was seen ready
int g_young = 0;                      // leg once: the removals its flush met
bool g_guestGone = false;             // the guest's leave has been torn down
bool g_meadowDropped = false;         // that teardown cleared the meadow lane's own away switch
bool g_guestActed = false;
MDB::SentCounts g_meadowBase{};       // leg owed: what the meadow lane had delivered before its changes

void Go(Host next) {
    g_host = next;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

void Mark() {
    g_mark[0] = Polls(false);
    g_mark[1] = Polls(true);
}
bool PolledPastMark() { return Polls(false) != g_mark[0] && Polls(true) != g_mark[1]; }

// A step that needs the guest: one gone is not measured.
bool GuestStill(coop::net::Session& session) {
    if (session.IsSlotWorldReady(kGuestSlot)) return true;
    Invalid(Miss::GuestSilent);
    return false;
}

bool Cut() {
    return coop::signal_sync::JoinSnapshotCaptured(kGuestSlot) && coop::email_sync::JoinSnapshotCaptured(kGuestSlot);
}

bool Make(bool mail, const std::wstring& name) {
    const char* const why = mail ? MakeMailNamed(name) : MakeSignalNamed(name);
    if (why) InvalidHere(Miss::RowRefused, why);
    return !why;
}

bool MakeNumbered(int leg, Rows& r) {
    if (!Make(r.mail, NumberedName(leg, r.made + 1))) return false;
    ++r.made;
    r.madeAt = r.changedAt = Polls(r.mail);
    return true;
}

bool Remove(Rows& r, const std::wstring& name) {
    if (!DeleteNamed(r.mail, name)) {
        InvalidHere(Miss::RowNotDeleted);
        return false;
    }
    r.changedAt = Polls(r.mail);
    return true;
}

// Leg once's row due longest goes once a poll has met it, one a call.
bool RemoveDue(Rows& r) {
    if (r.due.empty() || Polls(r.mail) == r.due.front().second) return true;
    if (!Remove(r, NumberedName(1, r.due.front().first))) return false;
    r.due.erase(r.due.begin());
    return true;
}

bool MakeEnds(int leg) {
    for (const Rows& r : g_rows)
        if (!Make(r.mail, EndName(leg, r.made))) return false;
    Fact("host: leg %d made %d signals and %d mails; both end rows are made", leg, g_rows[0].made, g_rows[1].made);
    return true;
}

void SayCost() {
    coop::subsystems::FlushCost signals, mails;
    coop::subsystems::LongestBeforeSlotReady(signals, mails);
    Fact("host: the flush's longest part over the run: signal_sync %.2f ms at %d row(s), email_sync %.2f ms at %d "
         "row(s)",
         signals.ms, signals.rows, mails.ms, mails.rows);
}

// Leg once's own subject, read at the guest's ready: its save was cut live, or the step before would have said, and
// the flush met a row of each list that no poll had.
bool OnceSubject() {
    SayCost();
    const int32_t signals = coop::signal_sync::RowsMetInFlush();
    const int32_t mails = coop::email_sync::RowsMetInFlush();
    g_young = coop::signal_sync::RemovalsMetInFlush() + coop::email_sync::RemovalsMetInFlush();
    Fact("host: leg once, the guest is ready; the flush met %d new signal(s), %d new mail(s) and %d removal(s)",
         signals, mails, g_young);
    if (signals > 0 && mails > 0) return true;
    char why[64];
    std::snprintf(why, sizeof(why), "%d signal(s), %d mail(s)", signals, mails);
    InvalidHere(Miss::SeedNoYoungRow, why);
    return false;
}

void FillLists() {
    if ((g_fill[0] || g_fill[1]) && !PolledPastMark()) {
        if (Late(kRowsBoundMs)) Invalid(Miss::NoPoll);
        return;
    }
    if (g_fill[0] == kFillSignals && g_fill[1] == kFillMails) {
        Send(Word::SeedFilled);
        return Go(Host::FillHeld);
    }
    for (int i = 0; i < kFillSignalsABatch && g_fill[0] < kFillSignals; ++i)
        if (!Make(false, FillName(++g_fill[0]))) return;
    for (int i = 0; i < kFillMailsABatch && g_fill[1] < kFillMails; ++i)
        if (!Make(true, FillName(++g_fill[1]))) return;
    Mark();
}

void Once(coop::net::Session& session) {
    if (!g_ready && session.IsSlotWorldReady(kGuestSlot)) {
        if (!OnceSubject()) return;
        g_ready = true;
        for (Rows& r : g_rows) r.readyAt = Polls(r.mail);
    } else if (g_ready && !GuestStill(session)) {
        return;
    }
    bool stopped = g_ready;
    for (Rows& r : g_rows) {
        if (!g_ready || Polls(r.mail) < r.readyAt + kPollsAfterReady) {
            stopped = false;
            // The pace, and one more as soon as a poll has met the last, so a row is untold at any moment.
            if (Now() >= r.nextMs || Polls(r.mail) != r.madeAt) {
                r.nextMs = Now() + kRowEveryMs;
                if (!MakeNumbered(1, r)) return;
                if (Removed(r.made)) r.due.push_back({r.made, r.madeAt});
            }
        }
        if (!RemoveDue(r)) return;
    }
    if (stopped) return Go(Host::OnceTail);
    if (Late(kJoinBoundMs)) Invalid(g_ready ? Miss::NoPoll : Miss::NeverJoinedAgain);
}

// The removals still due, then a poll of each lane past the last change, then the end rows.
void OnceTail(coop::net::Session& session) {
    if (!GuestStill(session)) return;
    bool told = true;
    for (Rows& r : g_rows) {
        if (!RemoveDue(r)) return;
        told = told && r.due.empty() && Polls(r.mail) != r.changedAt;
    }
    if (!told) {
        if (Late()) Invalid(Miss::NoPoll);
        return;
    }
    Send(Word::SeedYoung, static_cast<uint32_t>(g_young));
    if (MakeEnds(1)) Go(Host::OnceJudge);
}

// Leg once held: the lanes take no incoming row, the meadow database is away, and the rows the guest's save is to
// hold are made.
void StartOwed() {
    Hold::Set(Hold::Lane::Signals, true);
    Hold::Set(Hold::Lane::Mails, true);
    Hold::SetAway(Hold::Lane::Meadow, true);
    for (Rows& r : g_rows) {
        r = Rows{r.mail};
        while (r.made < kBaseRows)
            if (!MakeNumbered(2, r)) return;
    }
    if (!MS::EnsureResolved() || !MS::ApplyAddSignal(MSR::MakeRow(kHostBase))) return InvalidHere(Miss::SeedMeadow);
    Mark();
    Go(Host::BaseTold);
}

void GuestActs(coop::net::Session& session) {
    if (!GuestStill(session)) return;
    const size_t signals = coop::signal_sync::WaitingRows();
    const size_t mails = coop::email_sync::WaitingRows();
    const bool meadow = MDB::ParkedRow(MSR::HashOf(kGuestRow));
    if (g_guestActed && signals >= static_cast<size_t>(kGuestSignals) && mails >= 1 && meadow) {
        Fact("host: the guest's %zu signal line(s), %zu mail line(s) and meadow row wait; it is told to leave",
             signals, mails);
        g_guestGone = false;
        Send(Word::Leave);
        return Go(Host::Leaving2);
    }
    if (Late(kRowsBoundMs)) {
        char why[96];
        std::snprintf(why, sizeof(why), "%zu signal line(s), %zu mail line(s), meadow row %d wait on the host",
                      signals, mails, meadow ? 1 : 0);
        InvalidHere(Miss::RowsNeverWaited, why);
    }
}

// Between the guest's cut and its ready: rows go that its save holds, rows come that it does not, and then all three
// lists read as away.
void ChangeAndHoldAway(coop::net::Session& session) {
    if (session.IsSlotWorldReady(kGuestSlot)) return InvalidHere(Miss::SeedReadyTooSoon);
    if (!Cut()) {
        if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
        return;
    }
    for (Rows& r : g_rows) {
        if (!Remove(r, NumberedName(2, 3))) return;
        while (r.made < kOwedRows)
            if (!MakeNumbered(2, r)) return;
        if (!Remove(r, NumberedName(2, 13))) return;
    }
    g_meadowBase = MDB::SentLines();
    if (!MSR::TakeOut(kHostBase) || !MS::ApplyAddSignal(MSR::MakeRow(kHostNew))) return InvalidHere(Miss::SeedMeadow);
    Hold::SetAway(Hold::Lane::Signals, true);
    Hold::SetAway(Hold::Lane::Mails, true);
    Fact("host: leg owed, after the guest's cut: %d rows a list, two of them removed, one meadow row for another",
         kOwedRows);
    Go(Host::Away);
}

void ReadyWhileAway(coop::net::Session& session) {
    if (!session.IsSlotWorldReady(kGuestSlot)) {
        if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
        return;
    }
    SayCost();
    Fact("host: leg owed, the guest is ready with the three lists away; a seed is owed: signals %d, mails %d, "
         "meadow %d",
         coop::signal_sync::SeedOwedToAny() ? 1 : 0, coop::email_sync::SeedOwedToAny() ? 1 : 0,
         MDB::SeedOwedToAny() ? 1 : 0);
    // The subject, by the lanes' own word; the red that drops an owed seed owes none.
    if (!Hold::OwedOffRed() && !(coop::signal_sync::SeedOwedToAny() && coop::email_sync::SeedOwedToAny() &&
                                 MDB::SeedOwedToAny()))
        return InvalidHere(Miss::SeedReadyTooSoon);
    SeedLetGo();
    Go(Host::Lanes);
}

// Both lanes read their lists again, no seed waits, and the meadow's two waiting lines have gone to the guest.
void LanesBack(coop::net::Session& session) {
    if (!GuestStill(session)) return;
    const MDB::SentCounts sent = MDB::SentLines();
    if (coop::signal_sync::Settled() && coop::email_sync::Settled() && !coop::signal_sync::SeedOwedToAny() &&
        !coop::email_sync::SeedOwedToAny() && !MDB::SeedOwedToAny() && sent.appends > g_meadowBase.appends &&
        sent.deletes > g_meadowBase.deletes) {
        Mark();
        return Go(Host::LastPoll);
    }
    if (Late()) InvalidHere(Miss::SeedNeverSettled);
}

void HostWords() {
    Word w{};
    uint32_t a = 0;
    while (!Over() && NextWord(w, a)) {
        if (w == Word::PauseSaid) {
            SeedLetGo();
            g_host = Host::Over;
        } else if (w == Word::SeedFillHeld && g_host == Host::FillHeld) {
            g_guestGone = false;
            Send(Word::Leave);
            Go(Host::Leaving1);
        } else if (w == Word::SeedOnceOk && g_host == Host::OnceJudge) {
            StartOwed();
        } else if (w == Word::SeedGuestDid && g_host == Host::GuestActs) {
            g_guestActed = true;
        }
    }
}

}  // namespace

void SeedHostTick(coop::net::Session& session) {
    // Ahead of the meadow lane's tick of this frame, which would drain its waiting lines into the database.
    if (g_meadowDropped) {
        g_meadowDropped = false;
        Hold::SetAway(Hold::Lane::Meadow, true);
    }
    HostWords();
    if (Over()) return;
    switch (g_host) {
    case Host::Start: {
        if (!g_since) g_since = Now();
        ue_wrap::FVector me{}, guest{};
        if (GuestStands(session, me, guest) && coop::signal_sync::Settled() && coop::email_sync::Settled()) {
            Fact("host: arm seed, %d signals and %d mails come first", kFillSignals, kFillMails);
            return Go(Host::Fill);
        }
        if (Late(kJoinBoundMs)) Invalid(Miss::GuestNeverReady);
        return;
    }
    case Host::Fill: return FillLists();
    case Host::FillHeld:
        if (Late(kRowsBoundMs + kBoundMs)) Invalid(Miss::GuestSilent);
        return;
    case Host::Leaving1:
    case Host::Leaving2:
        if (!g_guestGone) {
            if (Late()) Invalid(Miss::GuestSilent);
            return;
        }
        Fact("host: the guest left; %zu signal and %zu mail line(s) wait; it is to join again",
             coop::signal_sync::WaitingRows(), coop::email_sync::WaitingRows());
        return Go(g_host == Host::Leaving1 ? Host::Cut1 : Host::Cut2);
    case Host::Cut1:
        if (Cut() && coop::signal_sync::Settled() && coop::email_sync::Settled()) {
            for (Rows& r : g_rows) r = Rows{r.mail};
            return Go(Host::Once);
        }
        if (session.IsSlotWorldReady(kGuestSlot))
            return InvalidHere(Cut() ? Miss::SeedNeverSettled : Miss::SeedNotCut);
        if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
        return;
    case Host::Once: return Once(session);
    case Host::OnceTail: return OnceTail(session);
    case Host::OnceJudge:   // no bound here or at OwedJudge: the guest bounds its own steps and says the verdict
    case Host::OwedJudge:
        GuestStill(session);
        return;
    case Host::BaseTold:
        if (!GuestStill(session)) return;
        if (PolledPastMark()) {
            Send(Word::SeedBase);
            return Go(Host::GuestActs);
        }
        if (Late()) Invalid(Miss::NoPoll);
        return;
    case Host::GuestActs: return GuestActs(session);
    case Host::Cut2: return ChangeAndHoldAway(session);
    case Host::Away: return ReadyWhileAway(session);
    case Host::Lanes: return LanesBack(session);
    case Host::LastPoll:
        if (!GuestStill(session)) return;
        if (PolledPastMark()) {
            if (MakeEnds(2)) Go(Host::OwedJudge);
            return;
        }
        if (Late()) Invalid(Miss::NoPoll);
        return;
    case Host::Over:
        return;
    }
}

void SeedLetGo() {
    for (const Hold::Lane lane : {Hold::Lane::Signals, Hold::Lane::Mails, Hold::Lane::Meadow})
        if (Hold::Away(lane)) Hold::SetAway(lane, false);
    Hold::Set(Hold::Lane::Signals, false);
    Hold::Set(Hold::Lane::Mails, false);
    g_meadowDropped = false;
}

bool SeedGuestGone() {
    if (g_host < Host::Leaving1 || g_host == Host::Over) return false;
    g_guestGone = true;
    g_meadowDropped = Hold::Away(Hold::Lane::Meadow);
    return true;
}

void SeedReset() {
    g_host = Host::Start;
    g_since = 0;
    for (Rows& r : g_rows) r = Rows{r.mail};
    for (int& n : g_fill) n = 0;
    g_ready = false;
    g_young = 0;
    g_guestGone = false;
    g_meadowDropped = false;
    g_guestActed = false;
    g_meadowBase = {};
    ResetGuestSteps();
}

}  // namespace coop::dev::ask_stuck_drill::detail
