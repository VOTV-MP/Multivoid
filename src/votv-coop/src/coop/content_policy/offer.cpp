// coop/content_policy/offer.cpp -- see coop/content_policy/offer.h.

#include "coop/content_policy/offer.h"

#include "coop/content_policy/policy.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "coop/content_policy/offer_prompt.h"
#include "l10n/l10n.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::content_policy::offer {
namespace {

using server_memory::Answer;

// When the window opens, as a pure machine over the three arming events, so the order they come in cannot matter and
// a selftest can walk it. Kinds are bits of a mask.
struct Machine {
    enum class Act : uint8_t { None, Arm, Merge, Passive };
    struct Step {
        Act      act = Act::None;
        uint32_t kinds = 0;
    };

    bool     worldReady = false;
    bool     joined = false;
    bool     listEnd = false;   // the host has announced every file it offers, in this world
    bool     answered = false;  // this session's window was answered: no second window
    bool     open = false;
    uint32_t offered = 0;       // a provider said the host offers this kind
    uint32_t listed = 0;        // the window or the hint row has named this kind once

    // `asking`: the policy is `ask` for a client. `unasked`: the kinds this host has no answer for. `shown`: the window is on
    // screen: a kind that first shows up after the player clicked (the answer not applied yet) is not merged into a window that
    // is gone, it arms a NEW window with every kind still unasked, and the click, now of a past window, is discarded.
    Step Evaluate(bool asking, uint32_t unasked, bool shown = true) {
        if (!worldReady || !joined || !asking) return {};
        const uint32_t fresh = offered & unasked & ~listed;
        if (!fresh) return {};
        listed |= fresh;
        if (open && !shown) {
            listed |= offered & unasked;
            return {Act::Arm, offered & unasked};
        }
        if (open) return {Act::Merge, fresh};
        if (!answered) {
            open = true;
            return {Act::Arm, fresh};
        }
        return {Act::Passive, fresh};
    }
    void Closed() {
        open = false;
        answered = true;
    }
    // The button's window: shown whatever was answered before, and leaving it is not an answer.
    void Reopened() { open = true; }
    void Left() { open = false; }
};

// Reopen()'s one condition, pure so that the selftest can walk it.
constexpr bool Reopens(bool asking, uint32_t offered) { return asking && offered != 0; }

Machine           g_machine;
std::vector<CanReopenFn> g_canListeners;
bool              g_canTold = false;   // the value the listeners were told last
TallyFn           g_provider[kKindCount] = {};
Book              g_book;   // the file module's, registered at boot
uint64_t          g_token = 0;   // bumped at each Arm: a click carries the one of the window it was made in

uint32_t UnaskedMask() {
    uint32_t mask = 0;
    for (size_t i = 0; i < kKindCount; ++i)
        if (Unasked(static_cast<Kind>(i))) mask |= 1u << i;
    return mask;
}

std::vector<Entry> EntriesOf(uint32_t mask) {
    std::vector<Entry> entries;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!(mask & (1u << i))) continue;
        Entry e;
        e.kind = static_cast<Kind>(i);
        if (g_provider[i]) e.tally = g_provider[i]();
        List(e.kind);   // marks what this window covers: a yes to it lets those files alone be downloaded
        e.inForce = AnswerInForce(e.kind);
        entries.push_back(e);
    }
    return entries;
}

std::string HostNick() { return coop::text::ToUtf8(coop::roster_ledger::DisplayName(0)); }

void Run() {
    const Machine::Step step = g_machine.Evaluate(Asking(), UnaskedMask(), offer_prompt::IsOpen());
    if (step.act == Machine::Act::None) return;
    const std::vector<Entry> entries = EntriesOf(step.kinds);
    switch (step.act) {
        case Machine::Act::Arm:
            offer_prompt::Arm(++g_token, HostKey(), HostNick(), entries.data(), entries.size(), /*reopened=*/false, Mark());
            break;
        case Machine::Act::Merge:
            offer_prompt::Merge(entries.data(), entries.size(), Mark());
            break;
        case Machine::Act::Passive: {
            // No second window: one hint row that names the way back.
            coop::hint_feed::Style style;
            style.keep = coop::hint_feed::Keep::Transient;  // this peer's own notice
            coop::hint_feed::Say(l10n::T("More custom content is offered: pause menu > Players > Custom content"),
                                 coop::hint_feed::Kind::Notice, style);
            break;
        }
        case Machine::Act::None: break;
    }
}

// Reads CanReopen() again and tells the listeners when it is not what they were told last.
void TellCanReopen() {
    const bool can = CanReopen();
    if (can == g_canTold) return;
    g_canTold = can;
    // By index: a listener that registers another one must not invalidate this walk.
    for (size_t i = 0; i < g_canListeners.size(); ++i) g_canListeners[i](can);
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

void RegisterProvider(Kind kind, TallyFn tally) { g_provider[static_cast<size_t>(kind)] = tally; }

void RegisterBook(const Book& book) { g_book = book; }
Listing List(Kind kind) { return g_book.list ? g_book.list(kind) : Listing{}; }
uint32_t Mark() { return g_book.mark ? g_book.mark() : 0; }
void Answered(Kind kind, bool yes, uint32_t upTo) {
    if (g_book.answered) g_book.answered(kind, yes, upTo);
}

void NoteOffered(Kind kind) {
    g_machine.offered |= 1u << static_cast<size_t>(kind);
    Run();
    TellCanReopen();
}

void OnListEnd() {
    UE_LOGI("content_policy: the host has announced every file it offers");
    g_machine.listEnd = true;
    Run();
}

void OnWorldChange() { g_machine.listEnd = false; }

void OnWorldReady() {
    g_machine.worldReady = true;
    Run();
}

void OnJoined() {
    g_machine.joined = true;
    Run();
}

void Recheck() {
    // The player asked to be asked again (Forget, or `ask` chosen while connected): a window answered or listed before does
    // not hold the kinds still unasked back.
    g_machine.answered = false;
    g_machine.listed &= ~UnaskedMask();
    Run();
}

void OnDisconnect() {
    g_machine = Machine{};
    offer_prompt::Clear();
    TellCanReopen();
}

bool CanReopen() { return Reopens(Asking(), g_machine.offered); }

void OnCanReopen(CanReopenFn fn) { g_canListeners.push_back(fn); }

void PolicyMoved() { TellCanReopen(); }

bool Reopen() {
    if (!CanReopen()) return false;
    const std::vector<Entry> entries = EntriesOf(g_machine.offered);
    g_machine.Reopened();
    offer_prompt::Arm(++g_token, HostKey(), HostNick(), entries.data(), entries.size(), /*reopened=*/true, Mark());
    return true;
}

void LeaveReopened(uint64_t token) {
    if (token == g_token) g_machine.Left();
}

void SubmitAnswer(uint64_t token, const std::string& hostKey, const std::string& nick, const Answer (&choices)[kKindCount],
                  bool remember, uint32_t upTo) {
    std::array<Answer, kKindCount> copy{};
    for (size_t i = 0; i < kKindCount; ++i) copy[i] = choices[i];
    ue_wrap::game_thread::Post([token, hostKey, nick, copy, remember, upTo] {
        // A click of a window that is gone (a newer one was armed since): its answers were for the kinds that window listed,
        // and the newer window lists every kind still unasked.
        if (token != g_token) {
            UE_LOGI("content_policy: a click of a window that was replaced since was discarded");
            return;
        }
        Answer local[kKindCount];
        for (size_t i = 0; i < kKindCount; ++i) local[i] = copy[i];
        // A reconnect between the window's arming and the click: another host is connected, and the answer was given
        // for the one that is gone, so it is dropped and the window of the new session stands as it is.
        if (!ApplyAnswer(hostKey, nick, local, remember, upTo)) {
            UE_LOGW("content_policy: an answer for a host that is no longer connected was dropped");
            return;
        }
        g_machine.Closed();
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
        constexpr uint32_t k0 = 1u << 0, k1 = 1u << 1, k2 = 1u << 2;

        // The three arming events in any order: only the last of them opens the window.
        {
            Machine m;
            m.offered |= k0;
            check(m.Evaluate(true, k0).act == Act::None, "an offer alone opens nothing");
            m.worldReady = true;
            check(m.Evaluate(true, k0).act == Act::None, "an offer and the world, with no join yet, opens nothing");
            m.joined = true;
            const Machine::Step s = m.Evaluate(true, k0);
            check(s.act == Act::Arm && s.kinds == k0, "the last of the three events opens the window with the kind");
            check(m.Evaluate(true, k0).act == Act::None, "a kind named once is not named again");
        }
        {
            Machine m;
            m.joined = true;
            m.worldReady = true;
            check(m.Evaluate(true, k0).act == Act::None, "no offer, no window");
            m.offered |= k0;
            check(m.Evaluate(true, k0).act == Act::Arm, "the first offer is the last event: the window opens");
        }
        // A kind that first shows up after the click, before its answer is applied, arms a new window of every kind unasked.
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;
            m.Evaluate(true, k0 | k1);   // the window opens for k0
            m.offered |= k1;
            const Machine::Step later = m.Evaluate(true, k0 | k1, false);   // the player clicked: the window is not on screen
            check(later.act == Act::Arm && later.kinds == (k0 | k1), "a kind offered after the click arms a new window of every unasked kind");
        }
        // The policy and the answers gate it.
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;
            check(m.Evaluate(false, k0).act == Act::None, "a policy that is not ask opens nothing");
            check(m.Evaluate(true, 0).act == Act::None, "a kind this host has an answer for opens nothing");
            check(m.Evaluate(true, k0).act == Act::Arm, "the same kind, unasked, opens it once the gate lets it");
        }
        // A kind offered while the window is open is merged; one offered after the answer is a hint row, once.
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;
            m.Evaluate(true, k0 | k1 | k2);
            m.offered |= k1;
            const Machine::Step merge = m.Evaluate(true, k0 | k1 | k2);
            check(merge.act == Act::Merge && merge.kinds == k1, "a kind offered while the window is open is merged");
            m.Closed();
            m.offered |= k2;
            const Machine::Step passive = m.Evaluate(true, k2);
            check(passive.act == Act::Passive && passive.kinds == k2,
                  "a kind offered after the answer is a hint row, not a second window");
            check(m.Evaluate(true, k2).act == Act::None, "and it is said once");
        }
        // "Not now" ends this session's window and nothing opens it again.
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;
            m.Evaluate(true, k0);
            m.Closed();
            check(m.Evaluate(true, k0).act == Act::None && !m.open, "after the answer the same kind opens nothing");
        }
        // A reopened window left with Back answers nothing: what was answered stays answered, and what was not stays open.
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;
            m.Evaluate(true, k0);
            m.Closed();
            m.Reopened();
            m.Left();
            check(!m.open && m.answered, "reopened and left over an answered window leaves it answered");
        }
        {
            Machine m;
            m.worldReady = m.joined = true;
            m.offered = k0;   // this host's answer is remembered: nothing to ask
            m.Evaluate(true, 0);
            m.Reopened();
            m.Left();
            check(!m.open && !m.answered, "reopened and left with nothing answered leaves the session unanswered");
            m.offered |= k1;
            check(m.Evaluate(true, k1).act == Act::Arm, "and a kind offered later still gets its window");
        }
        // The window can be reopened only by a process that asks and has been offered a kind.
        check(Reopens(true, k0), "a client under ask with a kind offered can reopen the window");
        check(!Reopens(true, 0), "with nothing offered there is no window to reopen");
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
