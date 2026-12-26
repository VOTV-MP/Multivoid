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
#include "l10n/mark.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::content_policy::offer {
namespace {

using server_memory::Answer;

// The files of each kind that wait to be told of.
using PerKind = std::array<uint32_t, kKindCount>;

// The files that wait for the one line that tells of them. The host names a file as a print starts or a picture is hung, and may
// name several: the line waits until none has been named for kQuietMs, at most kLineLongestMs after the first.
class Gather {
public:
    static constexpr double kQuietMs = 3000.0, kLongestMs = kLineLongestMs;

    // `files` wait untold now. True when their line is due; none gathers then.
    bool Feed(uint32_t files, double nowMs) {
        if (m_count == 0) m_firstMs = nowMs;
        if (m_count != files) m_lastMs = nowMs;
        m_count = files;
        if (!Due(nowMs)) return false;
        m_count = 0;
        return true;
    }
    void Drop() { m_count = 0; }
    bool Due(double nowMs) const { return m_count != 0 && (nowMs - m_lastMs >= kQuietMs || nowMs - m_firstMs >= kLongestMs); }
    uint32_t Count() const { return m_count; }

private:
    uint32_t m_count = 0;
    double   m_firstMs = 0, m_lastMs = 0;   // when the first of them, and the last, was seen
};

// When the window opens by itself and when a line is said, as a pure machine, so the order the facts come in cannot
// matter and a selftest can walk it. Kinds are bits of a mask.
struct Machine {
    enum class Act : uint8_t { None, Arm, Line };
    struct Step {
        Act      act = Act::None;
        uint32_t kinds = 0;      // Arm: the kinds its window lists
        PerKind  files{};        // Line: how many of each kind it tells
    };

    bool worldReady = false;
    bool joined = false;
    bool listEnd = false;       // the host has announced every file it offers, in this world
    bool chanceSpent = false;   // this connection's automatic window has had its moment
    bool answering = false;     // a click is posted and not applied yet
    Gather gather;              // empty whenever no line may come

    // `asking`: the policy is `ask` for a client. `scanned`: the kept files are known. `open`: a window stands. `fresh`:
    // the kinds this host has no answer for that have a file named. `untold`: per kind, the files that wait for a yes, that
    // no window has listed and no line has told.
    Step Evaluate(bool asking, bool scanned, bool open, uint32_t fresh, const PerKind& untold = {}, double nowMs = 0) {
        const auto none = [this] {
            gather.Drop();
            return Step{};
        };
        if (!asking) return none();
        if (!chanceSpent) {
            // A click on its way is applied first: a window armed now would discard it as one of a replaced window.
            if (!worldReady || !joined || !listEnd || !scanned || answering) return none();
            chanceSpent = true;
            if (fresh && !open) {
                gather.Drop();
                return {Act::Arm, fresh};
            }
        }
        if (open || answering) return none();
        uint32_t files = 0;
        for (const uint32_t n : untold) files += n;
        if (files == 0 || !worldReady || !joined || !listEnd) return none();   // a world change: the host names its files again
        if (!gather.Feed(files, nowMs)) return {};
        return {Act::Line, 0, untold};
    }
};

// Reopen()'s one condition and what counts as waiting for a yes, pure so that the selftest can walk them.
constexpr bool Reopens(bool asking, uint32_t named) { return asking && named != 0; }
constexpr bool Waits(bool unasked, Downloads downloads) { return unasked || downloads == Downloads::Listed; }
// Whether a kind's files this PC does not have are ones the player has not said yes to: all but where a yes covers every file.
constexpr bool Lacks(Downloads downloads) { return downloads != Downloads::All; }

Machine           g_machine;
std::vector<ReopenableFn> g_listeners;
Reopenable        g_told;            // the value the listeners were told last
Book              g_book;            // the file module's, registered at boot
uint64_t          g_seenRevision = 0;
bool              g_moved = false;   // the policy or a window moved since the last Tick
uint64_t          g_token = 0;       // bumped at each Arm: a click carries the one of the window it was made in
uint32_t          g_armed = 0;       // windows armed and lines said, for the drill's read
uint32_t          g_lines = 0;
uint32_t          g_modelsTold = 0;  // the models the lines told, for the same read
bool              g_noWait = false;  // [dev] the drill's red: the first named file counts as the end of the host's list
bool              g_lateRow = false; // [dev] the drill's red: only the first group after the join is told
bool              g_lateSpent = false;   // ...and it has been
bool              g_blindNo = false;     // [dev] the drill's red: the number leaves out a kind answered No
bool              g_silentPicture = false;  // [dev] the drill's red: a picture named in play gets no line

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

// The kinds with a file waiting for a yes, and in `files` how many files those are. A kind answered No does not wait.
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

// The host's named files this PC does not have because the player has not said yes, a kind answered No among them.
uint32_t MissingFiles() {
    uint32_t files = 0;
    if (g_blindNo) {
        WaitingMask(files);
        return files;
    }
    for (size_t i = 0; i < kKindCount; ++i) {
        const Kind kind = static_cast<Kind>(i);
        if (g_book.pending && Lacks(DownloadsOf(kind))) files += g_book.pending(kind);
    }
    return files;
}

// Of the waiting kinds' files, those no window has listed and no line has told.
PerKind UntoldOf(uint32_t waiting) {
    PerKind untold{};
    if (!g_book.untold || (g_lateRow && g_lateSpent)) return untold;
    for (size_t i = 0; i < kKindCount; ++i) {
        const Kind kind = static_cast<Kind>(i);
        if (g_silentPicture && kind == Kind::Pictures) continue;
        if (waiting & (1u << i)) untold[i] = g_book.untold(kind);
    }
    return untold;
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

void SayRow(const char* text) {
    coop::hint_feed::Style style;
    style.keep = coop::hint_feed::Keep::Transient;  // this peer's own notice
    coop::hint_feed::Say(text, coop::hint_feed::Kind::Content, style);
}

// The line that tells of files of one kind alone, for one file and for more, in Kind order.
struct AddedText {
    const char* one;
    const char* many;
};
constexpr AddedText kAddedText[] = {
    {L10N_MARK("The host added a custom picture. Download it: pause menu > Players > Custom content"),
     L10N_MARK("The host added %d custom pictures. Download them: pause menu > Players > Custom content")},
    {L10N_MARK("The host added a 3D printer model. Download it: pause menu > Players > Custom content"),
     L10N_MARK("The host added %d 3D printer models. Download them: pause menu > Players > Custom content")},
    {L10N_MARK("The host added a player skin. Download it: pause menu > Players > Custom content"),
     L10N_MARK("The host added %d player skins. Download them: pause menu > Players > Custom content")},
};
static_assert(sizeof(kAddedText) / sizeof(kAddedText[0]) == kKindCount, "every content kind needs its line");

// The one line that tells what the host added, by the kinds and their number.
void SayAdded(const PerKind& files) {
    uint32_t count = 0;
    size_t kinds = 0, only = 0;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (files[i] == 0) continue;
        count += files[i];
        only = i;
        ++kinds;
    }
    const char* const text =
        kinds > 1 ? l10n::T("The host added %d custom files. Download them: pause menu > Players > Custom content")
                  : l10n::T(count == 1 ? kAddedText[only].one : kAddedText[only].many);
    char line[256];
    if (count == 1) SayRow(text);
    else if (l10n::Fmt(line, sizeof(line), text, static_cast<int>(count)) >= 0) SayRow(line);
}

double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void Run() {
    if (g_noWait && NamedMask() != 0) g_machine.listEnd = true;
    uint32_t files = 0;
    const uint32_t waiting = WaitingMask(files);
    const Machine::Step step = g_machine.Evaluate(Asking(), g_book.scanned && g_book.scanned(), offer_prompt::IsOpen(),
                                                  NamedMask() & UnaskedMask(), UntoldOf(waiting), NowMs());
    switch (step.act) {
        case Machine::Act::Arm:
            Arm(step.kinds, /*reopened=*/false);
            break;
        case Machine::Act::Line:
            // No window: one line that names the way back.
            ++g_lines;
            g_lateSpent = true;
            g_modelsTold += step.files[static_cast<size_t>(Kind::Models)];
            SayAdded(step.files);
            for (size_t i = 0; i < kKindCount; ++i)
                if (step.files[i] != 0 && g_book.tell) g_book.tell(static_cast<Kind>(i));
            break;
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
    g_blindNo = coop::config::ResolveFlag(coop::config_registry::rows::content_blind_no);
    g_silentPicture = coop::config::ResolveFlag(coop::config_registry::rows::content_silent_picture);
}

Counts ReadCounts() { return Counts{g_machine.chanceSpent, g_armed, g_lines, g_modelsTold, g_machine.gather.Count(),
                  g_book.named ? g_book.named(Kind::Models) : 0, g_book.named ? g_book.named(Kind::Pictures) : 0,
                  g_book.named ? g_book.named(Kind::Skins) : 0}; }
Listing List(Kind kind) { return g_book.list ? g_book.list(kind) : Listing{}; }
uint32_t Mark() { return g_book.mark ? g_book.mark() : 0; }
void Answered(Kind kind, bool yes, uint32_t upTo) {
    if (g_book.answered) g_book.answered(kind, yes, upTo);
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
    if (revision == g_seenRevision && !g_moved && !(g_machine.gather.Count() && g_machine.gather.Due(NowMs()))) return;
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
    g_lateSpent = false;
    offer_prompt::Clear();
    TellButton();
}

Reopenable Button() {
    Reopenable b;
    b.shown = Reopens(Asking(), NamedMask());
    if (b.shown) b.pending = MissingFiles();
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
        constexpr size_t kP = static_cast<size_t>(Kind::Pictures), kM = static_cast<size_t>(Kind::Models);
        constexpr double kQ = Gather::kQuietMs;
        const auto ready = [] {
            Machine m;
            m.worldReady = m.joined = m.listEnd = true;
            return m;
        };
        const auto files = [](uint32_t pictures, uint32_t models) {
            PerKind f{};
            f[static_cast<size_t>(Kind::Pictures)] = pictures;
            f[static_cast<size_t>(Kind::Models)] = models;
            return f;
        };

        // The window's chance waits for all four facts, in whatever order they come.
        for (int missing = 0; missing < 4; ++missing) {
            Machine m = ready();
            if (missing == 0) m.worldReady = false;
            if (missing == 1) m.joined = false;
            if (missing == 2) m.listEnd = false;
            check(m.Evaluate(true, missing != 3, false, k0).act == Act::None && !m.chanceSpent,
                  "with one of the world, the join, the list's end and the kept files missing, no window yet");
            m.worldReady = m.joined = m.listEnd = true;
            const Machine::Step s = m.Evaluate(true, true, false, k0 | k1);
            check(s.act == Act::Arm && s.kinds == (k0 | k1) && m.chanceSpent, "the last of them opens it with every fresh kind");
            check(m.Evaluate(true, true, true, k0).act == Act::None, "a standing window is not opened again, nor hinted");
        }
        // Files named in play: no window, one line for those named close together, and one more for each later group.
        {
            Machine m = ready();
            check(m.Evaluate(true, true, false, 0).act == Act::None && m.chanceSpent, "nothing named as the player joins");
            check(m.Evaluate(true, true, false, k0, files(1, 0), 0).act == Act::None && !m.gather.Due(kQ - 1),
                  "a picture named: its line waits for more");
            check(m.Evaluate(true, true, false, k0, files(2, 0), kQ - 1).act == Act::None && !m.gather.Due(kQ), "another: it waits again");
            Machine::Step s = m.Evaluate(true, true, false, k0, files(2, 0), 2 * kQ);
            check(m.gather.Count() == 0 && s.act == Act::Line && s.files[kP] == 2 && s.files[kM] == 0, "then one line tells both");
            check(m.Evaluate(true, true, false, k0, files(0, 0), 2 * kQ).act == Act::None, "told: no second line for them");
            m.Evaluate(true, true, false, k0, files(1, 0), 3 * kQ);
            s = m.Evaluate(true, true, false, k0, files(1, 0), 4 * kQ);
            check(s.act == Act::Line && s.files[kP] == 1, "a picture named later has a line of its own: no yes needed between");
            m.Evaluate(true, true, false, k1, files(0, 1), 5 * kQ);
            s = m.Evaluate(true, true, false, k1, files(0, 1), 6 * kQ);
            check(s.act == Act::Line && s.files[kM] == 1 && s.files[kP] == 0, "and so has a model");
            m.Evaluate(true, true, false, k0 | k1, files(1, 1), 7 * kQ);
            s = m.Evaluate(true, true, false, k0 | k1, files(1, 1), 8 * kQ);
            check(s.act == Act::Line && s.files[kP] == 1 && s.files[kM] == 1, "kinds named together share one line, each counted");

            m = ready();
            m.chanceSpent = true;
            for (double t = 0; t < Gather::kLongestMs; t += kQ / 2)
                check(m.Evaluate(true, true, false, 0, files(0, 1 + static_cast<uint32_t>(t)), t).act == Act::None, "files keep coming");
            check(m.Evaluate(true, true, false, 0, files(0, 99), Gather::kLongestMs).act == Act::Line, "the line waits so long and no longer");
        }
        // No line under a window, while its click is on the way, with a world changing or with the policy not asking.
        {
            Machine m = ready();
            m.chanceSpent = true;
            m.Evaluate(true, true, false, 0, files(0, 1), 0);
            check(m.Evaluate(true, true, true, 0, files(0, 1), kQ).act == Act::None && m.gather.Count() == 0, "no line under a window");
            m.answering = true;
            check(m.Evaluate(true, true, false, 0, files(0, 1), kQ).act == Act::None && m.gather.Count() == 0,
                  "nor while its click is on the way");
            m.answering = false;
            check(m.Evaluate(true, true, false, 0, files(0, 0), 2 * kQ).act == Act::None && m.gather.Count() == 0,
                  "nothing untold, nothing said");
            m.listEnd = false;
            check(m.Evaluate(true, true, false, 0, files(0, 1), 3 * kQ).act == Act::None && m.gather.Count() == 0,
                  "a world change: the list's end first");
            m.listEnd = true;
            check(m.Evaluate(false, true, false, 0, files(0, 1), 4 * kQ).act == Act::None && m.gather.Count() == 0, "not asking: no line");
            m.Evaluate(true, true, false, 0, files(0, 1), 5 * kQ);
            check(m.Evaluate(true, true, false, 0, files(0, 1), 6 * kQ).act == Act::Line, "then the line");
        }
        // A click on its way holds the window back and keeps the chance.
        {
            Machine m = ready();
            m.answering = true;
            check(m.Evaluate(true, true, false, k0).act == Act::None && !m.chanceSpent, "no window over an unapplied click");
            m.answering = false;
            check(m.Evaluate(true, true, false, k0).act == Act::Arm, "the window once the click is applied");
        }
        // A policy that does not ask leaves the chance unused: switching to `ask` later shows the window.
        {
            Machine m = ready();
            check(m.Evaluate(false, true, false, k0).act == Act::None && !m.chanceSpent, "not asking: nothing, nothing spent");
            check(m.Evaluate(true, true, false, k0).act == Act::Arm, "asking again, the chance is there");
        }
        // The chance given again (a Forget, `ask` chosen while connected).
        {
            Machine m = ready();
            m.Evaluate(true, true, false, 0);
            m.chanceSpent = false;
            check(m.Evaluate(true, true, false, k0).act == Act::Arm, "a chance given again opens for a kind now unasked");
        }
        // A window already standing (the button's) takes the chance.
        {
            Machine m = ready();
            check(m.Evaluate(true, true, true, k0).act == Act::None && m.chanceSpent, "the button's window stands: spent");
        }
        // A world change before the chance: the end of the list is waited for again.
        {
            Machine m = ready();
            m.listEnd = false;   // OnWorldChange
            check(m.Evaluate(true, true, false, k0).act == Act::None, "the rows went with the world: not yet");
            m.listEnd = true;
            check(m.Evaluate(true, true, false, k0).act == Act::Arm, "the host's word again: the window");
        }
        // A file waits for a yes of an unanswered kind or one answered to the listed, never of a No or a yes to all.
        check(Waits(true, Downloads::None) && Waits(false, Downloads::Listed), "unasked and listed kinds wait");
        check(!Waits(false, Downloads::None) && !Waits(false, Downloads::All), "a No and a yes to every file wait for nothing");
        // The number counts what this PC lacks for want of a yes, a No's files too.
        check(Lacks(Downloads::None) && Lacks(Downloads::Listed), "a No, an unasked and a listed kind are counted");
        check(!Lacks(Downloads::All), "a yes to every file leaves nothing to count");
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
