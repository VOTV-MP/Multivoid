// coop/content_policy/offer.cpp -- see coop/content_policy/offer.h.

#include "coop/content_policy/offer.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/policy.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "coop/content_policy/offer_prompt.h"
#include "l10n/l10n.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::content_policy::offer {
namespace {

using server_memory::Answer;

// When the window opens by itself and when the hint row is said, as a pure machine, so the order the facts come in cannot
// matter and a selftest can walk it. Kinds are bits of a mask.
struct Machine {
    enum class Act : uint8_t { None, Arm, Line };
    struct Step {
        Act      act = Act::None;
        uint32_t kinds = 0;
    };

    bool worldReady = false;
    bool joined = false;
    bool listEnd = false;       // the host has announced every file it offers, in this world
    bool chanceSpent = false;   // this connection's automatic window has had its moment
    bool answering = false;     // a click is posted and not applied yet
    bool lineSaid = false;      // since the last yes

    // `asking`: the policy is `ask` for a client. `scanned`: the kept files are known. `open`: a window stands. `fresh`:
    // the kinds this host has no answer for that have a file named. `pending`: the kinds, unanswered or answered yes to the
    // listed, with a file not downloaded for want of a yes. `late`: of those, the kinds that ask again (AsksAgain) with a
    // file no window has listed.
    Step Evaluate(bool asking, bool scanned, bool open, uint32_t fresh, uint32_t pending, uint32_t late = 0) {
        if (!asking) return {};
        if (!chanceSpent) {
            // A click on its way is applied first: a window armed now would discard it as one of a replaced window.
            if (!worldReady || !joined || !listEnd || !scanned || answering) return {};
            chanceSpent = true;
            if (fresh && !open) return {Act::Arm, fresh};
        }
        if (open || answering) return {};
        // Under a world change the host names its files again: the window waits for the list's end, so it opens once.
        if (late) return worldReady && joined && listEnd ? Step{Act::Arm, late} : Step{};
        if (lineSaid || !pending) return {};
        lineSaid = true;
        return {Act::Line, pending};
    }
};

// Reopen()'s one condition and what counts as waiting for a yes, pure so that the selftest can walk them.
constexpr bool Reopens(bool asking, uint32_t named) { return asking && named != 0; }
constexpr bool Waits(bool unasked, Downloads downloads) { return unasked || downloads == Downloads::Listed; }
// A kind whose file, named after the join's window, opens the window again. A model is one print the host makes, and its
// copy is a box without the file; pictures come in numbers, and theirs is the hint row.
constexpr bool AsksAgain(Kind kind) { return kind == Kind::Models; }

Machine           g_machine;
std::vector<ReopenableFn> g_listeners;
Reopenable        g_told;            // the value the listeners were told last
Book              g_book;            // the file module's, registered at boot
uint64_t          g_seenRevision = 0;
bool              g_moved = false;   // the policy or a window moved since the last Tick
uint64_t          g_token = 0;       // bumped at each Arm: a click carries the one of the window it was made in
uint32_t          g_armed = 0;       // windows armed and hint rows said, for the drill's read
uint32_t          g_lines = 0;
bool              g_noWait = false;  // [dev] the drill's red: the first named file counts as the end of the host's list
bool              g_lateRow = false; // [dev] the drill's red: a model named later gets the hint row, as a picture does

uint32_t UnaskedMask() {
    uint32_t mask = 0;
    for (size_t i = 0; i < kKindCount; ++i)
        if (Unasked(static_cast<Kind>(i))) mask |= 1u << i;
    return mask;
}

uint32_t NamedMask() {
    uint32_t mask = 0;
    for (size_t i = 0; i < kKindCount; ++i)
        if (g_book.named && g_book.named(static_cast<Kind>(i)) != 0) mask |= 1u << i;
    return mask;
}

// The kinds with a file waiting for a yes, and in `files` how many files those are.
uint32_t WaitingMask(uint32_t& files) {
    uint32_t mask = 0;
    files = 0;
    for (size_t i = 0; i < kKindCount; ++i) {
        const Kind kind = static_cast<Kind>(i);
        if (!g_book.pending || !Waits(Unasked(kind), DownloadsOf(kind))) continue;
        const uint32_t n = g_book.pending(kind);
        if (n != 0) mask |= 1u << i;
        files += n;
    }
    return mask;
}

// The kinds of `waiting` that open the window again: one that asks again, with a file no window has listed.
uint32_t LateMask(uint32_t waiting) {
    uint32_t mask = 0;
    for (size_t i = 0; i < kKindCount; ++i) {
        const Kind kind = static_cast<Kind>(i);
        if ((waiting & (1u << i)) && AsksAgain(kind) && g_book.unlisted && g_book.unlisted(kind) != 0) mask |= 1u << i;
    }
    return g_lateRow ? 0 : mask;
}

std::vector<Entry> EntriesOf(uint32_t mask) {
    std::vector<Entry> entries;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!(mask & (1u << i))) continue;
        Entry e;
        e.kind = static_cast<Kind>(i);
        e.listing = List(e.kind);   // marks what this window covers: a yes to it lets those files alone be downloaded
        e.inForce = AnswerInForce(e.kind);
        e.keptYes = LastingYes(e.kind);
        entries.push_back(e);
    }
    return entries;
}

std::string HostNick() { return coop::text::ToUtf8(coop::roster_ledger::DisplayName(0)); }

void Arm(uint32_t mask, bool reopened) {
    const std::vector<Entry> entries = EntriesOf(mask);
    offer_prompt::Arm(++g_token, HostKey(), HostNick(), entries.data(), entries.size(), reopened, Mark());
    ++g_armed;
}

void Run() {
    if (g_noWait && NamedMask() != 0) g_machine.listEnd = true;
    uint32_t files = 0;
    const uint32_t waiting = WaitingMask(files);
    const Machine::Step step = g_machine.Evaluate(Asking(), g_book.scanned && g_book.scanned(), offer_prompt::IsOpen(),
                                                  NamedMask() & UnaskedMask(), waiting, LateMask(waiting));
    switch (step.act) {
        case Machine::Act::Arm:
            Arm(step.kinds, /*reopened=*/false);
            break;
        case Machine::Act::Line: {
            ++g_lines;
            // No window: one hint row that names the way back.
            coop::hint_feed::Style style;
            style.keep = coop::hint_feed::Keep::Transient;  // this peer's own notice
            coop::hint_feed::Say(l10n::T("More custom content is offered: pause menu > Players > Custom content"),
                                 coop::hint_feed::Kind::Notice, style);
            break;
        }
        case Machine::Act::None: break;
    }
}

// Reads the button again and tells the listeners when it is not what they were told last.
void TellButton() {
    const Reopenable now = Button();
    if (now.shown == g_told.shown && now.pending == g_told.pending) return;
    g_told = now;
    // By index: a listener that registers another one must not invalidate this walk.
    for (size_t i = 0; i < g_listeners.size(); ++i) g_listeners[i](now);
}

void Look() {
    Run();
    TellButton();
}

}  // namespace

std::string BytesText(uint64_t bytes) {
    char buf[32];
    if (bytes < 1024ull * 1024ull)
        std::snprintf(buf, sizeof(buf), "%llu KB", static_cast<unsigned long long>((bytes + 1023) / 1024));
    else
        std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

void RegisterBook(const Book& book) {
    g_book = book;
    g_noWait = coop::config::ResolveFlag(coop::config_registry::rows::content_no_wait);
    g_lateRow = coop::config::ResolveFlag(coop::config_registry::rows::content_late_row);
}

Counts ReadCounts() { return Counts{g_machine.chanceSpent, g_armed, g_lines}; }
Listing List(Kind kind) { return g_book.list ? g_book.list(kind) : Listing{}; }
uint32_t Mark() { return g_book.mark ? g_book.mark() : 0; }
void Answered(Kind kind, bool yes, uint32_t upTo) {
    if (g_book.answered) g_book.answered(kind, yes, upTo);
    if (yes) g_machine.lineSaid = false;
    g_moved = true;
}

void OnWorldReady() {
    g_machine.worldReady = true;
    Look();
}

void OnJoined() {
    g_machine.joined = true;
    Look();
}

void OnListEnd() {
    UE_LOGI("content_policy: the host has announced every file it offers");
    g_machine.listEnd = true;
    Look();
}

void OnWorldChange() { g_machine.listEnd = false; }

void Tick() {
    if (!g_book.revision) return;
    const uint64_t revision = g_book.revision();
    if (revision == g_seenRevision && !g_moved) return;
    g_seenRevision = revision;
    g_moved = false;
    Look();
}

void Recheck() {
    // The player asked to be asked again (Forget, or `ask` chosen while connected): the window has its chance again.
    g_machine.chanceSpent = false;
    Look();
}

void OnDisconnect() {
    g_machine = Machine{};
    g_moved = false;
    g_seenRevision = 0;
    offer_prompt::Clear();
    TellButton();
}

Reopenable Button() {
    Reopenable b;
    b.shown = Reopens(Asking(), NamedMask());
    if (b.shown) WaitingMask(b.pending);
    return b;
}

bool CanReopen() { return Button().shown; }

void OnCanReopen(ReopenableFn fn) { g_listeners.push_back(fn); }

void PolicyMoved() {
    g_moved = true;
    TellButton();
}

bool Reopen() {
    if (!CanReopen()) return false;
    Arm(NamedMask(), /*reopened=*/true);
    return true;
}

void LeaveReopened(uint64_t token) {
    if (token == g_token) g_moved = true;
}

void SubmitAnswer(uint64_t token, const std::string& hostKey, const std::string& nick, const answer_rule::Click& click,
                  uint32_t upTo) {
    g_machine.answering = true;
    ue_wrap::game_thread::Post([token, hostKey, nick, click, upTo] {
        g_machine.answering = false;
        // A click of a window that is gone (a newer one was armed since): its answers were for the files that window listed,
        // and the newer window lists what is named now.
        if (token != g_token) {
            UE_LOGI("content_policy: a click of a window that was replaced since was discarded");
            return;
        }
        // A reconnect between the window's arming and the click: another host is connected, and the answer was given
        // for the one that is gone, so it is dropped and the window of the new session stands as it is.
        if (!ApplyAnswer(hostKey, nick, click, upTo)) {
            UE_LOGW("content_policy: an answer for a host that is no longer connected was dropped");
            return;
        }
        Look();
    });
}

// ---- the boot selftest ----

bool RunSelftest() {
    static const bool kVerdict = [] {
        int pass = 0, total = 0;
        auto check = [&](bool ok, const char* what) {
            ++total;
            if (ok) { ++pass; return; }
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "offer selftest FAIL: %s", what);
        };
        using Act = Machine::Act;
        constexpr uint32_t k0 = 1u << 0, k1 = 1u << 1;
        const auto ready = [] {
            Machine m;
            m.worldReady = m.joined = m.listEnd = true;
            return m;
        };

        // The window's chance waits for all four facts, in whatever order they come.
        for (int missing = 0; missing < 4; ++missing) {
            Machine m = ready();
            if (missing == 0) m.worldReady = false;
            if (missing == 1) m.joined = false;
            if (missing == 2) m.listEnd = false;
            check(m.Evaluate(true, missing != 3, false, k0, k0).act == Act::None && !m.chanceSpent,
                  "with one of the world, the join, the list's end and the kept files missing, no window yet");
            m.worldReady = m.joined = m.listEnd = true;
            const Machine::Step s = m.Evaluate(true, true, false, k0 | k1, k0);
            check(s.act == Act::Arm && s.kinds == (k0 | k1) && m.chanceSpent, "the last of them opens it with every fresh kind");
            check(m.Evaluate(true, true, true, k0, k0).act == Act::None, "a standing window is not opened again, nor hinted");
        }
        // Nothing named, or every kind answered: the chance passes with nothing shown, and later files get one hint row.
        {
            Machine m = ready();
            check(m.Evaluate(true, true, false, 0, 0).act == Act::None && m.chanceSpent, "nothing to ask: no window");
            const Machine::Step line = m.Evaluate(true, true, false, k0, k0);
            check(line.act == Act::Line && line.kinds == k0, "a file named later is one hint row, not a window");
            check(m.Evaluate(true, true, false, k0, k0).act == Act::None, "said once");
            m.lineSaid = false;   // a yes
            check(m.Evaluate(true, true, false, 0, k0).act == Act::Line, "and once more after a yes, when files wait again");
        }
        // No row while a window stands, or while its click is on the way; none with nothing waiting.
        {
            Machine m = ready();
            m.chanceSpent = true;
            check(m.Evaluate(true, true, true, 0, k0).act == Act::None, "no row under a window");
            m.answering = true;
            check(m.Evaluate(true, true, false, 0, k0).act == Act::None, "no row while the click is on its way");
            m.answering = false;
            check(m.Evaluate(true, true, false, 0, 0).act == Act::None, "nothing waiting, nothing said");
            check(m.Evaluate(true, true, false, 0, k0).act == Act::Line, "then the row");
        }
        // A click on its way holds the window back and keeps the chance.
        {
            Machine m = ready();
            m.answering = true;
            check(m.Evaluate(true, true, false, k0, k0).act == Act::None && !m.chanceSpent, "no window over an unapplied click");
            m.answering = false;
            check(m.Evaluate(true, true, false, k0, k0).act == Act::Arm, "the window once the click is applied");
        }
        // Not now over files named after a yes leaves them waiting: no window for them again, one row at most.
        {
            Machine m = ready();
            m.chanceSpent = true;
            check(m.Evaluate(true, true, false, 0, k0).act == Act::Line && m.Evaluate(true, true, false, 0, k0).act == Act::None,
                  "files still waiting after Not now open no window and get one row");
        }
        // A kind that asks again: a file no window has listed opens the window again, for that kind alone, after a window
        // or none; a listed one does not. It waits for a standing window, a click on its way and the end of the list.
        {
            Machine m = ready();
            check(m.Evaluate(true, true, false, 0, 0).act == Act::None && m.chanceSpent, "nothing named as the player joins");
            const Machine::Step s = m.Evaluate(true, true, false, k0 | k1, k0 | k1, k1);
            check(s.act == Act::Arm && s.kinds == k1, "a later file of a kind that asks again opens the window for it alone");
            check(m.Evaluate(true, true, true, k1, k1, k1).act == Act::None, "one named under a standing window waits");
            m.answering = true;
            check(m.Evaluate(true, true, false, 0, k1, k1).act == Act::None, "and for the click on its way");
            m.answering = false;
            m.listEnd = false;
            check(m.Evaluate(true, true, false, 0, k1, k1).act == Act::None && !m.lineSaid, "and for the list's end, unsaid");
            m.listEnd = true;
            check(m.Evaluate(true, true, false, 0, k1, k1).act == Act::Arm, "then the window");
            check(m.Evaluate(true, true, false, 0, k1, 0).act == Act::Line, "listed and left waiting: the row, no window");
            check(m.Evaluate(true, true, false, 0, k1, k1).act == Act::Arm, "a row said before holds no window back");
            check(m.Evaluate(false, true, false, 0, k1, k1).act == Act::None, "not asking, no window");
        }
        check(AsksAgain(Kind::Models) && !AsksAgain(Kind::Pictures), "models ask again, pictures do not");
        // A policy that does not ask leaves the chance unused: switching to `ask` later shows the window.
        {
            Machine m = ready();
            check(m.Evaluate(false, true, false, k0, k0).act == Act::None && !m.chanceSpent, "not asking: nothing, nothing spent");
            check(m.Evaluate(true, true, false, k0, k0).act == Act::Arm, "asking again, the chance is there");
        }
        // The chance given again (a Forget, `ask` chosen while connected).
        {
            Machine m = ready();
            m.Evaluate(true, true, false, 0, 0);
            m.chanceSpent = false;
            check(m.Evaluate(true, true, false, k0, k0).act == Act::Arm, "a chance given again opens for a kind now unasked");
        }
        // A window already standing (the button's) takes the chance.
        {
            Machine m = ready();
            check(m.Evaluate(true, true, true, k0, k0).act == Act::None && m.chanceSpent, "the button's window stands: spent");
        }
        // A world change before the chance: the end of the list is waited for again.
        {
            Machine m = ready();
            m.listEnd = false;   // OnWorldChange
            check(m.Evaluate(true, true, false, k0, k0).act == Act::None, "the rows went with the world: not yet");
            m.listEnd = true;
            check(m.Evaluate(true, true, false, k0, k0).act == Act::Arm, "the host's word again: the window");
        }
        // A file waits for a yes of an unanswered kind or one answered to the listed, never of a No or a yes to all.
        check(Waits(true, Downloads::None) && Waits(false, Downloads::Listed), "unasked and listed kinds wait");
        check(!Waits(false, Downloads::None) && !Waits(false, Downloads::All), "a No and a yes to every file wait for nothing");
        // The window can be reopened only by a process that asks and has a file named.
        check(Reopens(true, k0), "a client under ask with a file named can reopen the window");
        check(!Reopens(true, 0), "with nothing named there is no window to reopen");
        check(!Reopens(false, k0), "a process that does not ask cannot reopen it");
        if (pass == total)
            UE_LOGI("offer selftest: ALL PASS (%d checks)", total);
        else
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "offer selftest: %d/%d checks passed", pass, total);
        return pass == total;
    }();
    return kVerdict;
}

}  // namespace coop::content_policy::offer
