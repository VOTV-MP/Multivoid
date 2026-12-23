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
    bool fetch = false;
    bool show = false;
};

// The truth table. Only a client that has read its host's key (the connect edge) has gates that open: before that, and
// after a disconnect, both are shut (a host or a solo player never asks them, so nothing is lost). For a client: `all`
// fetches and shows; `cached` shows what is held and fetches nothing; `off` and Closed do neither; `ask` follows this
// host's answer: this session's first (a click made in this session, remembered or not), else the remembered one, and an
// unasked host is a no.
Gates Compute(Mode mode, bool client, Answer remembered, Answer session) {
    if (!client) return {};
    switch (mode) {
        case Mode::All: return {true, true};
        case Mode::Cached: return {false, true};
        case Mode::Ask: {
            const Answer a = session != Answer::Unasked ? session : remembered;
            return {a == Answer::Yes, a == Answer::Yes};
        }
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

uint8_t Bits(const Gates& g) { return static_cast<uint8_t>((g.fetch ? 1 : 0) | (g.show ? 2 : 0)); }

// The one atomic cell per kind both gates read: bit 0 fetch, bit 1 show. Zero until the first resolve.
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
std::string                       g_sessionKey;   // the host key g_session was answered for
std::vector<void (*)(Kind)>       g_listeners;

// This session's answer for a kind, only while the host connected now is the one it was given for: another key's never applies.
Answer KeyedAnswer(const std::string& answeredFor, const std::string& host, Answer answer) {
    return answeredFor == host ? answer : Answer::Unasked;
}
Answer SessionAnswer(size_t kind) { return KeyedAnswer(g_sessionKey, g_hostKey, g_session[kind]); }

void Publish() {
    Gates next[kKindCount];
    for (size_t i = 0; i < kKindCount; ++i)
        next[i] = Compute(g_mode, g_client, server_memory::Remembered(g_hostKey, static_cast<Kind>(i)), SessionAnswer(i));
    const uint32_t changed = Store(g_published, next);
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!(changed & (1u << i))) continue;
        UE_LOGI("content_policy: %s fetch=%s show=%s (content.custom %s, %s)", kKindTokens[i],
                next[i].fetch ? "yes" : "no", next[i].show ? "yes" : "no", ModeName(g_mode),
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

bool MayFetch(Kind kind) { return g_published[static_cast<size_t>(kind)].load(std::memory_order_relaxed) & 1; }
bool MayShow(Kind kind) { return (g_published[static_cast<size_t>(kind)].load(std::memory_order_relaxed) & 2) != 0; }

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
    for (Answer& a : g_session) a = Answer::Unasked;   // an answer of an earlier connection never carries over
    g_sessionKey.clear();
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
    Publish();
    offer::Recheck();   // a kind this host was remembered for is unasked again: the window may open for it (E7)
}

std::string HostKey() { return g_hostKey; }

server_memory::Answer AnswerInForce(Kind kind) {
    const Answer session = SessionAnswer(static_cast<size_t>(kind));
    return session != Answer::Unasked ? session : server_memory::Remembered(g_hostKey, kind);
}

bool Unasked(Kind kind) { return AnswerInForce(kind) == Answer::Unasked; }

bool ApplyAnswer(const std::string& hostKey, const std::string& nick, const Answer (&choices)[kKindCount],
                 bool remember) {
    if (!g_client || hostKey != g_hostKey) return false;
    g_sessionKey = hostKey;
    for (size_t i = 0; i < kKindCount; ++i)
        if (choices[i] != Answer::Unasked) g_session[i] = choices[i];
    // An empty key is no memory: Remember refuses it, and the answer still holds for this session.
    if (remember && !server_memory::Remember(hostKey, nick, choices))
        UE_LOGW("content_policy: the answer is kept for this session only");
    Publish();
    return true;
}

void OnDisconnect() {
    g_client = false;
    g_hostKey.clear();
    g_sessionKey.clear();
    for (Answer& a : g_session) a = Answer::Unasked;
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
        check(!MayFetch(Kind::Pictures) && !MayShow(Kind::Pictures), "the gates are open before the row was resolved");

        // `ask`: this session's answer wins, else the remembered one, and an unasked host is a no.
        struct AskCase { Answer remembered, session; bool open; };
        const AskCase ask[] = {
            {Answer::Unasked, Answer::Unasked, false}, {Answer::Unasked, Answer::Yes, true},
            {Answer::Unasked, Answer::No, false},      {Answer::Yes, Answer::Unasked, true},
            {Answer::Yes, Answer::Yes, true},          {Answer::Yes, Answer::No, false},
            {Answer::No, Answer::Unasked, false},      {Answer::No, Answer::Yes, true},
            {Answer::No, Answer::No, false},
        };
        for (const AskCase& c : ask) {
            const Gates g = Compute(Mode::Ask, true, c.remembered, c.session);
            check(g.fetch == c.open && g.show == c.open, "ask: an answer decides both gates, this session's first");
        }
        // The other values do not look at an answer at all.
        for (const Answer r : kAnswers) {
            for (const Answer s : kAnswers) {
                const Gates all = Compute(Mode::All, true, r, s), cached = Compute(Mode::Cached, true, r, s);
                const Gates off = Compute(Mode::Off, true, r, s), closed = Compute(Mode::Closed, true, r, s);
                check(all.fetch && all.show, "all fetches and shows whatever was answered");
                check(!cached.fetch && cached.show, "cached shows what is held and fetches nothing");
                check(!off.fetch && !off.show, "off fetches and shows nothing");
                check(!closed.fetch && !closed.show, "a row that cannot be read fetches and shows nothing");
            }
        }
        // A process that is not a connected client (booting, joining, a host, a solo player) has both gates shut under every
        // value and every answer: nothing opens before the connect edge has read the host's key.
        bool allShut = true;
        for (const Mode m : kModes)
            for (const Answer a : kAnswers) {
                const Gates g = Compute(m, false, a, a);
                allShut = allShut && !g.fetch && !g.show;
            }
        check(allShut, "a process that is not a connected client has its gates shut");

        // An answer is for the host it was given to: another key's never applies.
        check(KeyedAnswer("gen:a", "gen:a", Answer::Yes) == Answer::Yes && KeyedAnswer("gen:a", "gen:b", Answer::Yes) == Answer::Unasked &&
                  KeyedAnswer("", "gen:b", Answer::No) == Answer::Unasked,
              "a session answer applies only to the host it was given for");

        check(ModeFromToken("ask") == Mode::Ask && ModeFromToken("all") == Mode::All &&
                  ModeFromToken("cached") == Mode::Cached && ModeFromToken("off") == Mode::Off,
              "the four tokens map to their modes");
        check(ModeFromToken("") == Mode::Closed && ModeFromToken("ALL") == Mode::Closed &&
                  ModeFromToken("all ") == Mode::Closed,
              "any other text is Closed");

        // The publish step: a change returns its kind, the same value returns nothing.
        std::atomic<uint8_t> cells[kKindCount];
        Gates open[kKindCount], shut[kKindCount];
        for (size_t i = 0; i < kKindCount; ++i) {
            cells[i].store(0);
            open[i] = {true, true};
        }
        const uint32_t every = (1u << kKindCount) - 1;
        check(Store(cells, shut) == 0, "a closed gate stored over a closed one changes nothing");
        check(Store(cells, open) == every && Store(cells, open) == 0, "an opened gate is announced once");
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
