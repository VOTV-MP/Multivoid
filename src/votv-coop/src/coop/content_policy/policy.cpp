// coop/content_policy/policy.cpp -- see coop/content_policy/policy.h.

#include "coop/content_policy/policy.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/server_memory.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/net/peer_admission.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::content_policy {
namespace {

using server_memory::Answer;

struct Gates {
    bool      show = false;
    Downloads downloads = Downloads::None;
};

// The truth table. Only a client that has read its host's key (the connect edge) has gates that open: before that, and
// after a disconnect, both are shut (a host or a solo player never asks them, so nothing is lost). For a client: `all`
// shows and downloads all; `cached` shows what is held and downloads nothing; `off` and Closed do neither; `ask` follows
// this host's answer: this session's first (a click made in this session, remembered or not), else the remembered one, and
// an unasked host is a no. A session yes covers every file when its Remember box was ticked (`lasting`), else the files the
// window listed; a remembered yes covers every file.
Gates Compute(Mode mode, bool client, Answer remembered, Answer session, bool lasting) {
    if (!client) return {};
    switch (mode) {
        case Mode::All: return {true, Downloads::All};
        case Mode::Cached: return {true, Downloads::None};
        case Mode::Ask:
            if (session != Answer::Unasked)
                return session == Answer::Yes ? Gates{true, lasting ? Downloads::All : Downloads::Listed} : Gates{};
            return remembered == Answer::Yes ? Gates{true, Downloads::All} : Gates{};
        case Mode::Off:
        case Mode::Closed: break;
    }
    return {};
}

Mode ModeFromToken(const std::string& token) {
    if (token == "ask") return Mode::Ask;
    if (token == "all") return Mode::All;
    if (token == "cached") return Mode::Cached;
    if (token == "off") return Mode::Off;
    return Mode::Closed;
}

const char* ModeName(Mode mode) {
    switch (mode) {
        case Mode::Ask: return "ask";
        case Mode::All: return "all";
        case Mode::Cached: return "cached";
        case Mode::Off: return "off";
        case Mode::Closed: break;
    }
    return "closed (the row is not readable)";
}

const char* DownloadsName(Downloads d) {
    return d == Downloads::All ? "all" : d == Downloads::Listed ? "listed" : "none";
}

uint8_t Bits(const Gates& g) { return static_cast<uint8_t>((g.show ? 1 : 0) | (static_cast<uint8_t>(g.downloads) << 1)); }

// The one atomic cell per kind both gates read: bit 0 show, bits 1-2 the downloads. Zero until the first resolve.
std::atomic<uint8_t> g_published[kKindCount];

// Stores `next` into `cells` and returns the mask of the kinds whose bits changed.
uint32_t Store(std::atomic<uint8_t>* cells, const Gates* next) {
    uint32_t changed = 0;
    for (size_t i = 0; i < kKindCount; ++i)
        if (cells[i].exchange(Bits(next[i]), std::memory_order_relaxed) != Bits(next[i])) changed |= 1u << i;
    return changed;
}

// Written on the game thread only; the mode and the role are atomics so that CurrentMode and Asking may be asked from
// any thread.
std::atomic<Mode>                 g_mode{Mode::Closed};
std::atomic<bool>                 g_client{false};
std::string                       g_hostKey;  // the proved host's, "" while not a client
Answer                            g_session[kKindCount] = {};
bool                              g_lasting[kKindCount] = {};   // that session answer came with Remember ticked
std::string                       g_sessionKey;   // the host key g_session was answered for
std::vector<void (*)(Kind)>       g_listeners;

// This session's answer for a kind, only while the host connected now is the one it was given for: another key's never applies.
Answer KeyedAnswer(const std::string& answeredFor, const std::string& host, Answer answer) {
    return answeredFor == host ? answer : Answer::Unasked;
}
Answer SessionAnswer(size_t kind) { return KeyedAnswer(g_sessionKey, g_hostKey, g_session[kind]); }

// Forget's step on this session's answers: none of them covers a file the host names later.
constexpr void ClearLasting(bool (&lasting)[kKindCount]) {
    for (bool& l : lasting) l = false;
}

void ForgetSessionAnswers() {
    for (Answer& a : g_session) a = Answer::Unasked;
    ClearLasting(g_lasting);
    g_sessionKey.clear();
}

answer_rule::Standing StandingNow(size_t kind) {
    return {SessionAnswer(kind), g_lasting[kind], server_memory::Remembered(g_hostKey, static_cast<Kind>(kind))};
}

void Publish() {
    Gates next[kKindCount];
    for (size_t i = 0; i < kKindCount; ++i)
        next[i] = Compute(g_mode, g_client, server_memory::Remembered(g_hostKey, static_cast<Kind>(i)), SessionAnswer(i),
                          g_lasting[i]);
    const uint32_t changed = Store(g_published, next);
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!(changed & (1u << i))) continue;
        UE_LOGI("content_policy: %s download=%s show=%s (content.custom %s, %s)", kKindTokens[i],
                DownloadsName(next[i].downloads), next[i].show ? "yes" : "no", ModeName(g_mode),
                g_client ? "a client" : "serving its own");
        // By index: a listener that registers another one must not invalidate this walk.
        for (size_t l = 0; l < g_listeners.size(); ++l) g_listeners[l](static_cast<Kind>(i));
    }
}

// The content.custom row changed, or is read for the first time: resolve it (fail-closed) and publish.
void OnRowChanged() {
    std::string token;
    const Mode before = g_mode;
    const config::FailClosedRead read = config::ResolveFailClosed(config_registry::rows::content_custom, token);
    g_mode = read == config::FailClosedRead::Value ? ModeFromToken(token) : Mode::Closed;
    Publish();
    offer::PolicyMoved();
    // A switch to `ask` while connected: the kinds already offered that this host has no answer for open the window (E7).
    if (g_client && g_mode == Mode::Ask && before != Mode::Ask) offer::Recheck();
}

}  // namespace

Downloads DownloadsOf(Kind kind) {
    return static_cast<Downloads>(g_published[static_cast<size_t>(kind)].load(std::memory_order_relaxed) >> 1);
}
bool MayShow(Kind kind) { return (g_published[static_cast<size_t>(kind)].load(std::memory_order_relaxed) & 1) != 0; }

void OnChange(void (*onChange)(Kind)) { g_listeners.push_back(onChange); }

void Init() {
    RunSelftest();  // each logs its own verdict, and each runs once
    offer::RunSelftest();
    transfer_hud::RunSelftest();
    server_memory::Load();
    config::Subscribe(config_registry::rows::content_custom, &OnRowChanged);
    OnRowChanged();
}

void OnClientConnected() {
    g_client = true;
    ForgetSessionAnswers();   // an answer of an earlier connection never carries over
    g_hostKey = net::peer_admission::ProvedHostKey();
    if (g_hostKey.empty())
        UE_LOGW("content_policy: the host's key is not proved yet -- no remembered answer applies to this session");
    Publish();
    offer::PolicyMoved();
}

Mode CurrentMode() { return g_mode; }

bool Asking() { return g_client && g_mode == Mode::Ask; }

void ForgetRemembered() {
    if (!server_memory::ForgetAll()) UE_LOGW("content_policy: the remembered servers are forgotten for this run only");
    ClearLasting(g_lasting);
    Publish();
    offer::Recheck();   // a kind this host was remembered for is unasked again: the window may open for it (E7)
}

std::string HostKey() { return g_hostKey; }

server_memory::Answer AnswerInForce(Kind kind) { return answer_rule::InForce(StandingNow(static_cast<size_t>(kind))); }

bool Unasked(Kind kind) { return AnswerInForce(kind) == Answer::Unasked; }

bool LastingYes(Kind kind) { return answer_rule::KeptYes(StandingNow(static_cast<size_t>(kind))); }

bool ApplyAnswer(const std::string& hostKey, const std::string& nick, const answer_rule::Click& click, uint32_t upTo) {
    if (!g_client || hostKey != g_hostKey) return false;
    // [dev] the model drill's red arm: every offered kind takes the button's one answer.
    static const bool joined = config::ResolveFlag(config_registry::rows::prn_answers_joined);
    answer_rule::Applied applied[kKindCount];
    for (size_t i = 0; i < kKindCount; ++i) {
        answer_rule::Choice choice = click.kind[i];
        if (joined && choice.answer != Answer::Unasked)
            choice.answer = click.button == answer_rule::Button::Download ? Answer::Yes : Answer::No;
        applied[i] = answer_rule::Apply(StandingNow(i), choice, click.button, click.remember, click.rememberMoved);
    }
    g_sessionKey = hostKey;
    Answer stored[kKindCount] = {};
    for (size_t i = 0; i < kKindCount; ++i) {
        g_session[i] = applied[i].next.session;
        g_lasting[i] = applied[i].next.lasting;
        stored[i] = applied[i].next.stored;
    }
    // An empty key is no memory, and the answer still holds for this session.
    if (!server_memory::Store(hostKey, nick, stored, click.remember))
        UE_LOGW("content_policy: the remembered servers were not updated; the answer holds for this run only");
    Publish();
    for (size_t i = 0; i < kKindCount; ++i)
        if (applied[i].mark != answer_rule::Mark::Keep)
            offer::Answered(static_cast<Kind>(i), applied[i].mark == answer_rule::Mark::Allow, upTo);
    return true;
}

void OnDisconnect() {
    g_client = false;
    g_hostKey.clear();
    ForgetSessionAnswers();
    Publish();
    offer::PolicyMoved();
}

// ---- the boot selftest ----

bool RunSelftest() {
    static const bool kVerdict = [] {
        int pass = 0, total = 0;
        auto check = [&](bool ok, const char* what) {
            ++total;
            if (ok) { ++pass; return; }
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "content_policy selftest FAIL: %s", what);
        };
        const Answer kAnswers[] = {Answer::Unasked, Answer::Yes, Answer::No};
        const Mode kModes[] = {Mode::Ask, Mode::All, Mode::Cached, Mode::Off, Mode::Closed};

        // Before the first resolve both gates are closed, so a fetch or a paint that runs ahead of the row's read
        // finds nothing allowed. (The selftest runs at the start of Init.)
        for (size_t i = 0; i < kKindCount; ++i)
            check(DownloadsOf(static_cast<Kind>(i)) == Downloads::None && !MayShow(static_cast<Kind>(i)),
                  "the gates are open before the row was resolved");

        // `ask`: this session's answer wins, else the remembered one, and an unasked host is a no. A session yes covers what
        // the window listed, unless it came with Remember ticked.
        struct AskCase { Answer remembered, session; bool lasting, shows; Downloads downloads; };
        const AskCase ask[] = {
            {Answer::Unasked, Answer::Unasked, false, false, Downloads::None},
            {Answer::Unasked, Answer::Yes, false, true, Downloads::Listed},
            {Answer::Unasked, Answer::Yes, true, true, Downloads::All},
            {Answer::Unasked, Answer::No, false, false, Downloads::None},
            {Answer::Yes, Answer::Unasked, false, true, Downloads::All},
            {Answer::Yes, Answer::Yes, false, true, Downloads::Listed},
            {Answer::Yes, Answer::Yes, true, true, Downloads::All},
            {Answer::Yes, Answer::No, false, false, Downloads::None},
            {Answer::No, Answer::Unasked, false, false, Downloads::None},
            {Answer::No, Answer::Yes, true, true, Downloads::All},
            {Answer::No, Answer::No, true, false, Downloads::None},
        };
        for (const AskCase& c : ask) {
            const Gates g = Compute(Mode::Ask, true, c.remembered, c.session, c.lasting);
            check(g.show == c.shows && g.downloads == c.downloads, "ask: the answers decide what shows and what is downloaded");
        }
        // Forget's step: a session yes that came with Remember covers from then on what its window listed alone.
        bool lasting[kKindCount];
        for (bool& l : lasting) l = true;
        ClearLasting(lasting);
        for (const bool l : lasting)
            check(!l && Compute(Mode::Ask, true, Answer::Unasked, Answer::Yes, l).downloads == Downloads::Listed,
                  "after a Forget a lasting yes covers the listed files alone");

        // The other values do not look at an answer at all.
        for (const Answer r : kAnswers) {
            for (const Answer s : kAnswers) {
                const Gates all = Compute(Mode::All, true, r, s, false), cached = Compute(Mode::Cached, true, r, s, true);
                const Gates off = Compute(Mode::Off, true, r, s, true), closed = Compute(Mode::Closed, true, r, s, true);
                check(all.show && all.downloads == Downloads::All, "all shows and downloads all whatever was answered");
                check(cached.show && cached.downloads == Downloads::None, "cached shows what is held and downloads nothing");
                check(!off.show && off.downloads == Downloads::None, "off shows and downloads nothing");
                check(!closed.show && closed.downloads == Downloads::None, "a row that cannot be read does neither");
            }
        }
        // A process that is not a connected client (booting, joining, a host, a solo player) has both gates shut under every
        // value and every answer: nothing opens before the connect edge has read the host's key.
        bool allShut = true;
        for (const Mode m : kModes)
            for (const Answer a : kAnswers) {
                const Gates g = Compute(m, false, a, a, true);
                allShut = allShut && !g.show && g.downloads == Downloads::None;
            }
        check(allShut, "a process that is not a connected client has its gates shut");

        // An answer is for the host it was given to: another key's never applies.
        check(KeyedAnswer("gen:a", "gen:a", Answer::Yes) == Answer::Yes && KeyedAnswer("gen:a", "gen:b", Answer::Yes) == Answer::Unasked &&
                  KeyedAnswer("", "gen:b", Answer::No) == Answer::Unasked,
              "a session answer applies only to the host it was given for");

        // The window's click (answer_rule), two kinds: A has a kept yes, B a session no.
        {
            using answer_rule::Applied;
            using answer_rule::Apply;
            using answer_rule::Mark;
            using answer_rule::Standing;
            constexpr answer_rule::Button dl = answer_rule::Button::Download, nn = answer_rule::Button::NotNow;
            const auto stands = [](const Applied& x, Answer session, bool lasting, Answer stored, Mark mark) {
                return x.next.session == session && x.next.lasting == lasting && x.next.stored == stored && x.mark == mark;
            };
            const auto downloads = [](const Standing& s) {
                return Compute(Mode::Ask, true, s.stored, s.session, s.lasting).downloads;
            };
            const Standing a{Answer::Unasked, false, Answer::Yes}, b{Answer::No, false, Answer::Unasked};
            const Standing keptNo{Answer::Unasked, false, Answer::No};
            const bool keptYes[] = {answer_rule::KeptYes(a), answer_rule::KeptYes(b), answer_rule::KeptYes(keptNo)};
            check(keptYes[0] && !keptYes[1] && !keptYes[2] && answer_rule::RememberStarts(keptYes, 3) &&
                      !answer_rule::RememberStarts(keptYes + 1, 2),
                  "Remember starts ticked only when an offered kind has a kept yes");
            check(answer_rule::KeptYes({Answer::Yes, true, Answer::Unasked}) &&
                      !answer_rule::KeptYes({Answer::Yes, false, Answer::Unasked}) &&
                      !answer_rule::KeptYes({Answer::No, true, Answer::No}),
                  "a yes given with Remember is a kept one, one without it and a no are not");
            check(answer_rule::TickStarts(Answer::Unasked) && answer_rule::TickStarts(Answer::Yes) &&
                      !answer_rule::TickStarts(Answer::No),
                  "a tick starts set unless the answer in force is no");
            const Applied overNo = Apply(keptNo, {Answer::Yes, true}, dl, false, false);
            check(stands(overNo, Answer::Yes, false, Answer::No, Mark::Allow) && downloads(overNo.next) == Downloads::Listed,
                  "over a kept no, a tick and Download are a yes for this session to the listed files, and the no stays kept");
            check(stands(Apply(a, {Answer::Yes, true}, dl, false, false), Answer::Yes, false, Answer::Unasked, Mark::Allow) &&
                      stands(Apply(a, {Answer::No, true}, dl, false, false), Answer::No, false, Answer::Unasked, Mark::Deny),
                  "an answer given without Remember takes the kept yes back, a yes and a no alike");
            // Reopened, Download at once.
            check(stands(Apply(a, {Answer::Yes, false}, dl, true, false), Answer::Unasked, false, Answer::Yes, Mark::Allow) &&
                      stands(Apply(b, {Answer::No, false}, dl, true, false), Answer::No, false, Answer::Unasked, Mark::Keep),
                  "Download at once keeps both answers, and the kept yes covers what is listed now");
            // The same with B ticked.
            check(stands(Apply(b, {Answer::Yes, true}, dl, true, false), Answer::Yes, true, Answer::Yes, Mark::Allow),
                  "a tick the player set is a yes, kept with Remember");
            // Remember taken off. A's kept yes was its only answer: it becomes this session's before it is forgotten.
            const Applied aOff = Apply(a, {Answer::Yes, false}, dl, false, true);
            check(stands(aOff, Answer::Yes, false, Answer::Unasked, Mark::Allow) && downloads(aOff.next) == Downloads::Listed &&
                      stands(Apply(b, {Answer::No, false}, dl, false, true), Answer::No, false, Answer::Unasked, Mark::Keep),
                  "Remember taken off: the kept yes goes on as this session's, so that kind still downloads; the other stays no");
            check(stands(Apply(keptNo, {Answer::No, false}, dl, false, true), Answer::Unasked, false, Answer::No, Mark::Keep),
                  "Remember taken off leaves a kept no");
            check(stands(Apply(b, {Answer::No, false}, dl, true, true), Answer::No, true, Answer::No, Mark::Keep),
                  "Remember set keeps an answer whose tick was not moved");
            // Not now over an answer in force, its tick unmoved.
            const Standing listed{Answer::Yes, false, Answer::Unasked};
            check(stands(Apply(listed, {Answer::No, false}, nn, false, false), Answer::Yes, false, Answer::Unasked, Mark::Keep) &&
                      stands(Apply(listed, {Answer::No, false}, nn, true, true), Answer::Yes, false, Answer::Unasked, Mark::Keep) &&
                      stands(Apply(a, {Answer::No, false}, nn, false, true), Answer::Unasked, false, Answer::Yes, Mark::Keep) &&
                      stands(Apply(b, {Answer::No, false}, nn, true, true), Answer::No, false, Answer::Unasked, Mark::Keep),
                  "Not now changes nothing of an answer in force, whatever Remember says");
            // Back posts no click: no kind has a choice.
            check(stands(Apply(a, {}, nn, false, true), Answer::Unasked, false, Answer::Yes, Mark::Keep) &&
                      stands(Apply(b, {}, nn, true, true), Answer::No, false, Answer::Unasked, Mark::Keep),
                  "with no choice nothing changes");
            // The first window: two kinds with no answer in force, their ticks as they start and not moved.
            const Standing fresh[2] = {};
            for (const Standing& kind : fresh) {
                const bool ticked = answer_rule::TickStarts(answer_rule::InForce(kind));
                check(ticked && stands(Apply(kind, {Answer::Yes, false}, dl, false, false), Answer::Yes, false, Answer::Unasked,
                                       Mark::Allow),
                      "the first window, Download with default ticks: every kind is a yes");
                check(stands(Apply(kind, {Answer::No, false}, nn, false, false), Answer::No, false, Answer::Unasked, Mark::Deny),
                      "the first window, Not now: every kind is a no");
                check(stands(Apply(kind, {Answer::No, false}, nn, true, true), Answer::No, true, Answer::No, Mark::Deny),
                      "Remember ticked with Not now keeps the no of a kind the click answers");
                check(stands(Apply(kind, {Answer::Yes, false}, dl, true, true), Answer::Yes, true, Answer::Yes, Mark::Allow),
                      "an unanswered kind's answer is kept when Remember is ticked");
            }
        }

        check(ModeFromToken("ask") == Mode::Ask && ModeFromToken("all") == Mode::All &&
                  ModeFromToken("cached") == Mode::Cached && ModeFromToken("off") == Mode::Off,
              "the four tokens map to their modes");
        check(ModeFromToken("") == Mode::Closed && ModeFromToken("ALL") == Mode::Closed &&
                  ModeFromToken("all ") == Mode::Closed,
              "any other text is Closed");

        // The publish step: a change returns its kind, the same value returns nothing.
        std::atomic<uint8_t> cells[kKindCount];
        Gates open[kKindCount], listed[kKindCount], shut[kKindCount];
        for (size_t i = 0; i < kKindCount; ++i) {
            cells[i].store(0);
            open[i] = {true, Downloads::All};
            listed[i] = {true, Downloads::Listed};
        }
        const uint32_t every = (1u << kKindCount) - 1;
        check(Store(cells, shut) == 0, "a closed gate stored over a closed one changes nothing");
        check(Store(cells, open) == every && Store(cells, open) == 0, "an opened gate is announced once");
        check(Store(cells, listed) == every, "a narrower download is announced");
        check(Store(cells, shut) == every, "a closed gate after an open one is announced");

        if (pass == total)
            UE_LOGI("content_policy selftest: ALL PASS (%d checks)", total);
        else
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "content_policy selftest: %d/%d checks passed",
                                          pass, total);
        return pass == total;
    }();
    return kVerdict;
}

}  // namespace coop::content_policy
