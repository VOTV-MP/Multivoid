// coop/dev/ask_stuck_drill_seed_guest.cpp -- the guest's steps of the seed arm, and its judge. It holds the first rows,
// leaves and joins the same host again from the menu, judges leg once when it holds that leg's two end rows, makes its
// own rows that wait on the host, leaves and joins again and judges leg owed the same way. A leg is judged once nothing
// waits in its lanes and each has polled since, so a delete held for a row just applied has been tried again. A leg
// that fails says the verdict and ends the run. The arm and the host's steps: ask_stuck_drill_seed.cpp.

#include "ask_stuck_drill_seed.h"

#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"
#include "coop/world/email_sync.h"

#include "ue_wrap/desk/meadow_store.h"

#include <cstdio>
#include <cwchar>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

using namespace seed;
namespace MSR = coop::dev::meadow_selftest_rows;
namespace MS = ue_wrap::meadow_store;

constexpr int kMostRows = 4096;   // the highest number a row is looked for under
constexpr int kSaidALane = 10;    // the wrong numbers said, a list and a leg

enum class Guest {
    FillWait, FillHave,
    LeaveWait, Leaving, Dialling,     // both leaves
    OnceRows, OnceSettle,
    BaseWait, BaseHave, Telling,
    OwedRows, OwedSettle,
    Done,
};

Guest g_guest = Guest::FillWait;
uint64_t g_since = 0;
int g_leg = 1;                        // the leg it leaves and joins for
bool g_filled = false, g_base = false, g_leaveSaid = false;   // the host's words
int g_young = -1;                     // leg once: the host's word of the removals its flush met
uint64_t g_seen[2] = {};              // the lanes' polls at the last look, or the mark a step waits past
int g_once[2] = {};                   // leg once: the numbered rows of each list
std::vector<std::wstring> g_names;
uint64_t g_nextDialMs = 0;
int g_dials = 0;

void GuestGo(Guest next) {
    g_guest = next;
    g_since = Now();
}

bool GuestLate(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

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

void Mark() {
    g_seen[0] = Polls(false);
    g_seen[1] = Polls(true);
}
bool PolledPastMark() { return Polls(false) != g_seen[0] && Polls(true) != g_seen[1]; }
// True once a lane here has polled since the last look: the lists are read then, not each frame.
bool Looks() {
    if (Polls(false) == g_seen[0] && Polls(true) == g_seen[1]) return false;
    Mark();
    return true;
}

bool NothingWaits() { return coop::signal_sync::WaitingRows() == 0 && coop::email_sync::WaitingRows() == 0; }

// The names of a list here that begin with `prefix`.
size_t Beginning(bool mail, const std::wstring& prefix) {
    NamesHere(mail, g_names);
    size_t n = 0;
    for (const std::wstring& name : g_names)
        if (name.compare(0, prefix.size(), prefix) == 0) ++n;
    return n;
}

bool HasBothEnds(int leg) {
    const std::wstring end = LegPrefix(leg) + L"end_";
    return Beginning(false, end) > 0 && Beginning(true, end) > 0;
}

// How many rows of this content the meadow database holds here, -1 while it cannot be read.
int MeadowRows(MSR::RowId r) {
    std::vector<uint64_t> seq;
    if (!MSR::ReadSequence(seq)) return -1;
    int n = 0;
    for (const uint64_t h : seq)
        if (h == MSR::HashOf(r)) ++n;
    return n;
}

struct Score {
    int made = 0;   // the numbered rows the end row says the list was given
    int missing = 0, doubled = 0, standing = 0, other = 0;
    bool Clean() const { return !missing && !doubled && !standing && !other; }
};

// One list against one leg: rows 1..made but those ending in 3 once each, no other of the leg, and in leg owed the
// guest's own two signals once each and the mail it removed gone.
Score Judge(int leg, bool mail) {
    Score s;
    const std::wstring prefix = LegPrefix(leg), end = prefix + L"end_";
    std::vector<int> count(kMostRows + 1);
    int own[kGuestSignals] = {};
    int ends = 0, removedMail = 0, said = 0;
    const auto say = [&](int n, const char* what) {
        if (said++ < kSaidALane)
            Fact("guest: leg %s, %s: n=%d %s", leg == 1 ? "once" : "owed", mail ? "mails" : "signals", n, what);
    };
    NamesHere(mail, g_names);
    for (const std::wstring& name : g_names) {
        if (mail && name == FillName(1)) ++removedMail;
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        if (name.compare(0, end.size(), end) == 0) {
            s.made = static_cast<int>(std::wcstol(name.c_str() + end.size(), nullptr, 10));
            ++ends;
            continue;
        }
        bool isOwn = false;
        for (int j = 0; j < kGuestSignals; ++j) {
            if (leg != 2 || mail || name != GuestName(j + 1)) continue;
            ++own[j];
            isOwn = true;
        }
        if (isOwn) continue;
        const wchar_t* const rest = name.c_str() + prefix.size();
        wchar_t* stop = nullptr;
        const long k = std::wcstol(rest, &stop, 10);
        if (*rest && !*stop && k >= 1 && k <= kMostRows) ++count[static_cast<size_t>(k)];
        else {
            ++s.other;
            say(0, "a row of the leg that nothing made");
        }
    }
    for (int k = 1; k <= kMostRows; ++k) {
        const int here = count[static_cast<size_t>(k)];
        const int want = k <= s.made && !Removed(k) ? 1 : 0;
        if (here == want) continue;
        if (want && !here) {
            ++s.missing;
            say(k, "missing");
        } else if (want) {
            s.doubled += here - 1;
            say(k, "stands more than once");
        } else if (k <= s.made) {
            s.standing += here;
            say(k, "was removed and stands");
        } else {
            s.other += here;
            say(k, "was never made and stands");
        }
    }
    for (int j = 0; j < kGuestSignals && leg == 2 && !mail; ++j) {
        if (!own[j]) {
            ++s.missing;
            say(j + 1, "of the guest's own is missing");
        } else if (own[j] > 1) {
            s.doubled += own[j] - 1;
            say(j + 1, "of the guest's own stands more than once");
        }
    }
    if (leg == 2 && removedMail) {
        s.standing += removedMail;
        say(1, "the mail the guest removed stands");
    }
    if (ends > 1) s.doubled += ends - 1;
    return s;
}

// The two lists' wrong numbers, for a leg that failed.
std::string Wrong(const char* leg, const Score& signals, const Score& mails) {
    char text[240];
    std::snprintf(text, sizeof(text),
                  "%s: signals missing=%d doubled=%d standing=%d other=%d, mails missing=%d doubled=%d standing=%d "
                  "other=%d",
                  leg, signals.missing, signals.doubled, signals.standing, signals.other, mails.missing,
                  mails.doubled, mails.standing, mails.other);
    return text;
}

void JudgeOnce() {
    const Score signals = Judge(1, false), mails = Judge(1, true);
    if (!signals.Clean() || !mails.Clean()) return GuestVerdict(false, Wrong("once", signals, mails).c_str());
    g_once[0] = signals.made;
    g_once[1] = mails.made;
    Fact("guest: leg once holds, %d signals and %d mails", signals.made, mails.made);
    Send(Word::SeedOnceOk);
    GuestGo(Guest::BaseWait);
}

void JudgeOwed() {
    const Score signals = Judge(2, false), mails = Judge(2, true);
    const int own = MeadowRows(kGuestRow), made = MeadowRows(kHostNew), removed = MeadowRows(kHostBase);
    if (own < 0 || made < 0 || removed < 0) return GuestUnmeasured(Miss::SeedMeadow);
    const bool meadow = own == 1 && made == 1 && removed == 0;
    char text[384];
    if (signals.Clean() && mails.Clean() && meadow) {
        std::snprintf(text, sizeof(text), "once %d signals %d mails, %d young; owed %d signals %d mails, meadow ok",
                      g_once[0], g_once[1], g_young, signals.made, mails.made);
        return GuestVerdict(true, text);
    }
    std::snprintf(text, sizeof(text), "%s; meadow rows: the guest's %d, the host's new %d, the removed one %d",
                  Wrong("owed", signals, mails).c_str(), own, made, removed);
    GuestVerdict(false, text);
}

// Leg owed, on the guest: two signals, a mail removed and a meadow row, which wait on the host.
void Act() {
    for (int j = 1; j <= kGuestSignals; ++j)
        if (const char* const why = MakeSignalNamed(GuestName(j))) return GuestUnmeasured(Miss::RowRefused, why);
    if (!DeleteNamed(true, FillName(1))) return GuestUnmeasured(Miss::RowNotDeleted);
    if (!MS::EnsureResolved() || !MS::ApplyAddSignal(MSR::MakeRow(kGuestRow)))
        return GuestUnmeasured(Miss::SeedMeadow);
    Mark();
    g_leg = 2;
    GuestGo(Guest::Telling);
}

void ReadWords() {
    Word w{};
    uint32_t a = 0;
    while (NextWord(w, a)) {
        if (w == Word::SeedFilled) g_filled = true;
        else if (w == Word::SeedBase) g_base = true;
        else if (w == Word::Leave) g_leaveSaid = true;
        else if (w == Word::SeedYoung) g_young = static_cast<int>(a);
    }
}

}  // namespace

void SeedGuestTick(coop::net::Session& session) {
    ReadWords();
    switch (g_guest) {
    case Guest::FillWait:
        if (!g_since) g_since = Now();
        if (g_filled) return GuestGo(Guest::FillHave);
        if (GuestLate(kJoinBoundMs)) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::FillHave:
        if (Looks() && Beginning(false, L"askstuck_fill_") == static_cast<size_t>(kFillSignals) &&
            Beginning(true, L"askstuck_fill_") == static_cast<size_t>(kFillMails)) {
            Send(Word::SeedFillHeld);
            return GuestGo(Guest::LeaveWait);
        }
        if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::RowsNeverCame);
        return;
    case Guest::LeaveWait:
        if (g_leaveSaid) {
            g_leaveSaid = false;
            // Set ahead of the leave: the session's end is torn down inside that call.
            GuestGo(Guest::Leaving);
            Fact("guest: leaving the session, to join the host again for leg %s", g_leg == 1 ? "once" : "owed");
            coop::net_pump::LeaveToMainMenu(session, "ask-stuck drill: the seed arm's guest leaves to join again");
            return;
        }
        if (GuestLate(kJoinBoundMs)) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::Dialling:
        if (GuestWorldStands()) {
            Mark();
            return GuestGo(g_leg == 1 ? Guest::OnceRows : Guest::OwedRows);
        }
        if (GuestLate(kJoinBoundMs)) GuestUnmeasured(Miss::NeverJoinedAgain);
        return;
    case Guest::OnceRows:
    case Guest::OwedRows: {
        const bool once = g_guest == Guest::OnceRows;
        if (Looks() && (!once || g_young >= 0) && HasBothEnds(once ? 1 : 2))
            return GuestGo(once ? Guest::OnceSettle : Guest::OwedSettle);
        if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::RowsNeverCame);
        return;
    }
    case Guest::OnceSettle:
    case Guest::OwedSettle:
        // The mark is the look that found the end rows.
        if (NothingWaits() && PolledPastMark()) return g_guest == Guest::OnceSettle ? JudgeOnce() : JudgeOwed();
        if (GuestLate()) GuestUnmeasured(Miss::RowsStayed);
        return;
    case Guest::BaseWait:
        if (g_base) {
            g_seen[0] = g_seen[1] = 0;   // look at once
            return GuestGo(Guest::BaseHave);
        }
        if (GuestLate()) GuestUnmeasured(Miss::GuestSilent);
        return;
    case Guest::BaseHave:
        if (Looks() && Beginning(false, LegPrefix(2)) == static_cast<size_t>(kBaseRows) &&
            Beginning(true, LegPrefix(2)) == static_cast<size_t>(kBaseRows) && MeadowRows(kHostBase) == 1)
            return Act();
        if (GuestLate(kRowsBoundMs)) GuestUnmeasured(Miss::RowsNeverCame);
        return;
    case Guest::Telling:
        // What these lanes send goes ahead of this peer's word.
        if (PolledPastMark()) {
            Send(Word::SeedGuestDid);
            return GuestGo(Guest::LeaveWait);
        }
        if (GuestLate()) GuestUnmeasured(Miss::NoPoll);
        return;
    case Guest::Leaving:
    case Guest::Done:
        return;
    }
}

bool SeedGuestRejoins() {
    if (g_guest == Guest::Leaving) GuestGo(Guest::Dialling);   // the end that followed its leave
    return g_guest == Guest::Dialling;
}

void SeedNoSession() {
    if (g_guest != Guest::Dialling) return;
    // One bound over every dial: a failed one ends a session too.
    if (GuestLate(kJoinBoundMs)) {
        g_guest = Guest::Done;
        return InvalidHere(Miss::NeverJoinedAgain);
    }
    DialTheHost(g_nextDialMs, g_dials);
}

namespace seed {

void ResetGuestSteps() {
    g_guest = Guest::FillWait;
    g_since = 0;
    g_leg = 1;
    g_filled = g_base = g_leaveSaid = false;
    g_young = -1;
    g_seen[0] = g_seen[1] = 0;
    g_once[0] = g_once[1] = 0;
    g_nextDialMs = 0;
    g_dials = 0;
}

}  // namespace seed

}  // namespace coop::dev::ask_stuck_drill::detail
