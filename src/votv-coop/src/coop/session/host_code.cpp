// coop/session/host_code.cpp -- see coop/session/host_code.h.

#include "coop/session/host_code.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/master_slots.h"
#include "coop/net/online_services.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/host_state.h"
#include "coop/session/shutdown.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace coop::host_code {

namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;
namespace hs    = coop::host_state;

subscription::SubscriberList<const View&> changed{"host_code.changed"};
subscription::SubscriberList<> announceStepEnded{"host_code.announceStepEnded"};

const char* StateName(State s) {
    switch (s) {
    case State::Empty:       return "Empty";
    case State::Getting:     return "Getting";
    case State::ServicesOff: return "ServicesOff";
    case State::Unreachable: return "Unreachable";
    case State::Unsupported: return "Unsupported";
    case State::Insecure:    return "Insecure";
    case State::Code:        return "Code";
    case State::Refused:     return "Refused";
    }
    return "?";
}

namespace {

// How an announce that returned not ok is told.
enum class Failure : uint8_t { ServicesOff, Refused, Unreachable };

Failure FailureOf(const lobby::HostInfo& info) {
    if (info.servicesOff) return Failure::ServicesOff;
    return info.refusedStatus != 0 ? Failure::Refused : Failure::Unreachable;
}

// What a transition asks the wrapper to say; the notices are said outside the lock.
enum Hint : unsigned { kHintNone = 0, kHintWhere = 1, kHintChanged = 2, kHintReach = 4 };

// The state of one hosted session, and the transitions over it. Pure: no clock, no engine, no thread, so the selftest drives
// them from stated inputs. The wrapper below owns the one instance, its mutex and every effect.
struct Core {
    State state = State::Empty;
    std::string code;          // the held code, for state Code
    std::string prevCode;      // the last code this session showed: "changed" is said only when a later Code differs from it
    std::string masterUrl;     // the master this host announces to, for the services-off and cleartext questions
    bool active = false;       // a hosted session began and has not ended
    uint16_t openPort = 0;     // our Direct listener's port, listed or hidden (0: none, brokered); the closed-port notice needs one
    bool hintedFirst = false;  // "your code is in the pause menu" was said this session
    bool untilGameEnds = false;
    bool renewBusy = false;
    bool reachSaid = false;    // the closed-port notice was said for the master's current "unreachable"
    std::string refusedWord;   // the master's word, for state Refused
    uint64_t lastSeq = 0;      // the newest announcer event applied: an older one (HeldCodeEvent::seq) is dropped
};

struct Out {
    bool changed = false;
    unsigned hints = kHintNone;
};

// A Direct begin is told even when the state does not move: the view's port did.
Out Begin(Core& c, const std::string& url, uint16_t openPort, bool servicesOff, bool insecure) {
    const State before = c.state;
    const uint16_t portBefore = c.openPort;
    c = Core{};
    c.active = true;
    c.openPort = openPort;
    c.masterUrl = url;
    c.state = servicesOff ? State::ServicesOff : insecure ? State::Insecure : State::Empty;
    return {before != c.state || portBefore != c.openPort, kHintNone};
}

// Told at once: the failure that brings a fallback may move no state (services off, a cleartext master).
Out Direct(Core& c, uint16_t port) {
    if (!c.active || c.openPort == port) return {};
    c.openPort = port;
    return {true, kHintNone};
}

Out AnnounceBegin(Core& c, const std::string& url, bool servicesOff, bool insecure) {
    if (!c.active) return {};
    c.masterUrl = url;
    const State before = c.state;
    c.state = servicesOff ? State::ServicesOff : insecure ? State::Insecure : State::Getting;
    c.code.clear();
    c.untilGameEnds = false;
    c.refusedWord.clear();
    return {before != c.state, kHintNone};
}

Out Failed(Core& c, Failure how, const std::string& word) {
    if (!c.active || c.state == State::Insecure) return {};
    const State before = c.state;
    const std::string wordBefore = c.refusedWord;
    c.code.clear();
    c.untilGameEnds = false;
    c.state = how == Failure::ServicesOff ? State::ServicesOff : how == Failure::Refused ? State::Refused : State::Unreachable;
    c.refusedWord = how == Failure::Refused ? word : std::string();
    return {before != c.state || wordBefore != c.refusedWord, kHintNone};
}

// An answered create or re-create, a renew's answer, the failure of a re-create or a change of the master's reach word, as the
// announcer tells it. The closed-port notice is for every Direct row, listed or hidden.
Out OnEvent(Core& c, const lobby::HeldCodeEvent& ev) {
    // A cleartext master holds no code of ours, and an event with no hosted session is a late one.
    if (!c.active || c.state == State::Insecure) return {};
    // Two publishers tell this list and no lock spans a delivery: what an older event says, a newer one already replaced. A reach-only
    // event says nothing of the code, so it neither is judged by the sequence nor moves it: an older code event after it still counts.
    if (ev.seq != 0 && !ev.reachOnly) {
        if (ev.seq < c.lastSeq) return {};
        c.lastSeq = ev.seq;
    }
    Out out;
    if (ev.reachOnly) {
        // Only the reach word changed: the code state is not told, whatever the pair is while a re-create is pending.
    } else if (ev.failure != lobby::HeldFailure::None) {
        // A re-create that no answer came of, or a refusal of it: told as an announce that failed is, with the same offers. The code
        // held is dropped (Failed): after a refusal the master no longer holds the lobby it was for.
        if (c.state == State::ServicesOff) return {};
        out = Failed(c, ev.failure == lobby::HeldFailure::Refused ? Failure::Refused : Failure::Unreachable, ev.refusedWord);
    } else if (!ev.answerOk) {
        // The renew's answer was lost: the pair is dropped and a re-create names the code the master holds.
        if (c.state == State::Code) {
            c.state = State::Getting;
            c.code.clear();
            out.changed = true;
        }
    } else if (ev.code.empty()) {
        out.changed = c.state != State::Unsupported;
        c.state = State::Unsupported;
        c.code.clear();
        c.refusedWord.clear();
    } else {
        out.changed = c.state != State::Code || c.code != ev.code;
        c.state = State::Code;
        c.code = ev.code;
        c.refusedWord.clear();
        if (out.changed) {
            if (!c.hintedFirst) out.hints |= kHintWhere;
            else if (ev.code != c.prevCode) out.hints |= kHintChanged;
            c.hintedFirst = true;
            c.prevCode = ev.code;
        }
    }
    // The master's own check of a Direct row, listed or hidden: told once for each time it finds the port closed. A listed row the
    // master finds unreachable is kept out of the browser, so a host who chose Listed learns here why nobody sees the game.
    if (ev.reach == lobby::Reach::Unreachable) {
        if (c.openPort != 0 && !c.reachSaid) {
            c.reachSaid = true;
            out.hints |= kHintReach;
        }
    } else if (ev.reach != lobby::Reach::Unknown) {
        c.reachSaid = false;
    }
    return out;
}

// The switch changed: a code that is held keeps working with services off, until the game ends, but nothing new is asked.
Out ServicesChanged(Core& c, bool offForMaster) {
    if (!c.active) return {};
    c.untilGameEnds = c.state == State::Code && offForMaster;
    // A failure the announcer's thread is retrying is retried no more with the switch off (the thread ends at its next pass, a first
    // create being a new contact): the line says why, and the switch coming on starts it again (OnServicesChanged).
    if (offForMaster && (c.state == State::Unreachable || c.state == State::Refused)) {
        c.state = State::ServicesOff;
        c.refusedWord.clear();
    }
    // Always told: the offers (New code, Retry) follow the switch whatever the state.
    return {true, kHintNone};
}

Out SetBusy(Core& c, bool busy) {
    if (!c.active || c.renewBusy == busy) return {};
    c.renewBusy = busy;
    return {true, kHintNone};
}

Out End(Core& c) {
    const bool was = c.active || c.state != State::Empty;
    c = Core{};
    return {was, kHintNone};
}

View ViewOf(const Core& c, bool retryable, bool offForMaster) {
    View v;
    v.state = c.state;
    if (c.state == State::Code) v.code = c.code;
    if (c.state == State::Refused) v.refusedWord = c.refusedWord;
    v.untilGameEnds = c.untilGameEnds;
    v.renewBusy = c.renewBusy;
    v.canRenew = c.active && c.state == State::Code && !c.untilGameEnds && !offForMaster;
    v.canRetry = c.active && (c.state == State::Unreachable || c.state == State::Refused) && retryable && !offForMaster;
    v.openPort = c.openPort;
    return v;
}

// The one line a state is logged as: its name and nothing of the code.
std::string StateLine(const View& v) {
    std::string line = "host_code: state ";
    line += StateName(v.state);
    if (v.untilGameEnds) line += " (until the game ends)";
    if (v.renewBusy) line += " (renewing)";
    return line;
}

std::mutex g_mu;
Core g_core;                       // guarded by g_mu
std::atomic<uint32_t> g_gen{0};    // bumped at every session's begin and end: a post of an older one is dropped

// The view as it stands, called with g_mu held. The master, the kept announce and the announcer are asked here: the order is g_mu, then
// theirs. Something to run again is the kept announce, or a re-create the announcer's own thread failed.
View Build(const Core& c) {
    hs::DeferredAnnounce armed;
    const bool retryable = hs::PeekDeferredAnnounce(armed) || hs::Announcer().Failing();
    return ViewOf(c, retryable, slots::ServicesOffFor(c.masterUrl));
}

void Publish(const View& v, uint32_t gen) {
    // The drill's control-page defect: the page never sees the code, so the judge of the page step must say it is behind.
    if (v.state == State::Code && coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_no_publish)) return;
    View told = v;
    // The drill's control-port defect: the page is told no port.
    if (coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_no_port)) told.openPort = 0;
    ue_wrap::game_thread::Post([told, gen] {
        if (gen != g_gen.load()) return;   // the session it was made for has ended
        changed.Call(told);
    });
}

void SayHints(unsigned hints, uint16_t openPort) {
    namespace HF = coop::hint_feed;
    // None of these carries the code: the code is in the menu and nowhere else.
    if (hints & kHintWhere) HF::Say(l10n::T("Your join code is in the pause menu (Players)"), HF::Kind::HostNotice);
    if (hints & kHintChanged) HF::Say(l10n::T("Your join code changed"), HF::Kind::HostNotice);
    if (hints & kHintReach) {
        char text[256];
        l10n::Fmt(text, sizeof(text),
                  l10n::T("Friends outside your network cannot reach your game: forward UDP port %u in your router"),
                  static_cast<unsigned>(openPort));
        HF::Say(text, HF::Kind::HostNotice);
    }
}

// Runs `f` on the state under the lock, then (lock released) logs, publishes and says what it asked.
template <class F>
void Mutate(F&& f) {
    Out out;
    View view;
    uint32_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        out = f(g_core);
        if (!out.changed && out.hints == kHintNone) return;
        view = Build(g_core);
        gen = g_gen.load();
    }
    if (out.changed) {
        UE_LOGI("%s", StateLine(view).c_str());
        Publish(view, gen);
    }
    // A line for a session that has ended is not said (the state it was made for is gone).
    if (out.hints != kHintNone && gen == g_gen.load()) SayHints(out.hints, view.openPort);
}

void OnAnnouncerEvent(const lobby::HeldCodeEvent& ev) {
    Mutate([&](Core& c) {
        // A lobby the announcer's own retry made: the master holds this host now, so the kept announce is spent, and the page's toggle
        // shows the visibility the lobby was made with (the announce that failed had set it to unlisted). Only for a session that is
        // still hosted: an event delivered while the end joins the thread belongs to a session that is over.
        if (ev.created && c.active) {
            hs::DisarmDeferredAnnounce();
            hs::g_listedState.store(ev.listed, std::memory_order_relaxed);
        }
        return OnEvent(c, ev);
    });
}

// host_state's lists: the kept announce is about to ask a master, was not made, and the lobby is over.
void OnAnnounceBegan(const std::string& master) { coop::host_code::AnnounceBegin(master); }
void OnAnnounceFailed(const lobby::HostInfo& info) { coop::host_code::AnnounceFailed(info); }

// Try now, on a worker (the announce blocks, and the callers are the game thread's): the kept announce when one is armed, else the
// announcer's own re-create of a lobby it held.
void RetryInBackground() {
    std::thread([] {
        try {
            if (coop::shutdown::IsShuttingDown()) return;
            hs::DeferredAnnounce armed;
            if (hs::PeekDeferredAnnounce(armed)) {
                // The drill's control-announce defect: the announce is never made, so the step ends with no code.
                const bool skip = coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_no_announce);
                if (!skip) hs::AnnounceFromArm(/*showTick=*/false);
                AnnounceStepFinished(skip);
            } else {
                hs::Announcer().RetryNow();
            }
        } catch (const std::exception& e) {
            UE_LOGW("host_code: the retry stopped on an exception: %s", ue_wrap::log::Text(e.what()).c_str());
        } catch (...) {
            UE_LOGW("host_code: the retry stopped on an exception: an unknown error");
        }
    }).detach();
}

// Game thread, from the online-services switch's subscriber. Services going off keeps a held code and offers nothing new.
void OnServicesChanged() {
    Mutate([&](Core& c) { return ServicesChanged(c, slots::ServicesOffFor(c.masterUrl)); });
    if (slots::ServicesOffFor(slots::Selected().url)) return;
    // Services came on for a host that was waiting on them, or whose retry stopped when they went off: it is made now, with no button.
    const View v = Now();
    if (v.state == State::ServicesOff || (v.state == State::Unreachable && v.canRetry)) RetryInBackground();
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    lobby::heldCodeEvents.Add(&OnAnnouncerEvent);
    hs::announceBegan.Add(&OnAnnounceBegan);
    hs::announceFailed.Add(&OnAnnounceFailed);
    hs::lobbyEnded.Add(&EndSession);
    coop::net::online_services::OnChange(&OnServicesChanged);
}

void BeginSession(const std::string& masterUrl, uint16_t openPort) {
    const bool off = slots::ServicesOffFor(masterUrl);
    const bool insecure = !off && !lobby::CodesAllowedFor(masterUrl);
    Mutate([&](Core& c) {
        g_gen.fetch_add(1);
        return Begin(c, masterUrl, openPort, off, insecure);
    });
}

void AnnounceBegin(const std::string& masterUrl) {
    const bool off = slots::ServicesOffFor(masterUrl);
    const bool insecure = !off && !lobby::CodesAllowedFor(masterUrl);
    Mutate([&](Core& c) { return AnnounceBegin(c, masterUrl, off, insecure); });
}

void AnnounceFailed(const lobby::HostInfo& info) {
    const Failure how = FailureOf(info);
    const std::string word = how == Failure::Refused ? coop::host_notice::RefusalWord(info) : std::string();
    Mutate([&](Core& c) { return Failed(c, how, word); });
}

void BecameDirect(uint16_t port) {
    Mutate([port](Core& c) { return Direct(c, port); });
}

void AnnounceStepFinished(bool skipped) {
    State s;
    uint32_t gen;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        s = g_core.state;
        gen = g_gen.load();
    }
    UE_LOGI("host_code: the start's announce step finished (state %s%s)", StateName(s), skipped ? ", the announce was skipped" : "");
    ue_wrap::game_thread::Post([gen] {
        if (gen != g_gen.load()) return;
        announceStepEnded.Call();
    });
}

void EndSession() {
    Mutate([](Core& c) {
        g_gen.fetch_add(1);   // a post of the session that ended is dropped from here on
        return End(c);
    });
}

View Now() {
    std::lock_guard<std::mutex> lk(g_mu);
    return Build(g_core);
}

bool Renew() {
    bool started = false;
    uint32_t gen = 0;
    Mutate([&](Core& c) {
        const View v = Build(c);
        if (!v.canRenew || c.renewBusy) return Out{};
        started = true;
        gen = g_gen.load();
        return SetBusy(c, true);
    });
    if (!started) return false;
    std::thread([gen] {
        bool answered = false;   // the renew returned: what became of the code was told or is known
        const auto stopped = [gen, &answered](const char* what) {
            UE_LOGW("host_code: the renew stopped on an exception: %s", ue_wrap::log::Text(what).c_str());
            Mutate([gen](Core& c) { return g_gen.load() != gen ? Out{} : SetBusy(c, false); });
            if (!answered && g_gen.load() == gen)
                coop::hint_feed::Say(l10n::T("Could not get a new code"), coop::hint_feed::Kind::HostNotice);
        };
        try {
            if (coop::shutdown::IsShuttingDown()) return;
            // The drill's control-renew defect: the renew is asked of nobody and applies nothing, so the old code comes back.
            const bool red = coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_renew_keeps);
            const lobby::RenewOutcome outcome = red ? lobby::RenewOutcome::NoLobby : hs::Announcer().RenewCode();
            answered = true;
            // Applied and Lost were told to OnAnnouncerEvent by the announcer before this returned; a refusal changed nothing.
            UE_LOGI("host_code: renew finished (%s)", outcome == lobby::RenewOutcome::Applied     ? "applied"
                                                      : outcome == lobby::RenewOutcome::Refused   ? "refused"
                                                      : outcome == lobby::RenewOutcome::Forgotten ? "the master forgot the lobby"
                                                      : outcome == lobby::RenewOutcome::Lost      ? "answer lost"
                                                                                                  : "nothing sent");
            Mutate([gen](Core& c) {
                if (g_gen.load() != gen) return Out{};
                return SetBusy(c, false);
            });
            // A line for a session that has ended is not said.
            if (g_gen.load() != gen) return;
            if (outcome == lobby::RenewOutcome::Refused)
                coop::hint_feed::Say(l10n::T("Could not get a new code"), coop::hint_feed::Kind::HostNotice);
            else if (outcome == lobby::RenewOutcome::Forgotten)
                coop::hint_feed::Say(l10n::T("Reconnecting to the server list, try again in a moment"), coop::hint_feed::Kind::HostNotice);
        } catch (const std::exception& e) {
            stopped(e.what());
        } catch (...) {
            stopped("an unknown error");
        }
    }).detach();
    return true;
}

bool Retry() {
    if (!Now().canRetry) return false;
    RetryInBackground();
    return true;
}

bool RunSelftest() {
    static bool ran = false;
    static bool passed = false;
    if (ran) return passed;
    ran = true;
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("host_code selftest: FAIL %s", what);
    };
    const std::string kA = "KQ7MX2WD", kB = "ZZ99ZZ99";
    constexpr uint16_t kPort = 47700;   // a Direct listener's port
    const auto code = [](const std::string& c, lobby::Reach r = lobby::Reach::Unknown) {
        lobby::HeldCodeEvent ev;
        ev.code = c;
        ev.codeTagPresent = !c.empty();
        ev.reach = r;
        return ev;
    };

    // The start: services off and a cleartext master are decided from the master's address, before any request.
    Core c;
    check(Begin(c, "m", kPort, true, false).changed && c.state == State::ServicesOff, "services off at the start is ServicesOff");
    check(AnnounceBegin(c, "m", true, false).changed == false, "an announce that finds services off stays ServicesOff");
    check(AnnounceBegin(c, "m", false, false).changed && c.state == State::Getting, "services on: the announce is Getting");
    Begin(c, "http://master.example:1", kPort, false, true);
    check(c.state == State::Insecure, "a cleartext master is Insecure");
    check(!OnEvent(c, code(kA)).changed && c.state == State::Insecure && c.code.empty(),
          "an answer's code is ignored under Insecure");
    check(!Failed(c, Failure::Unreachable, std::string()).changed && c.state == State::Insecure, "a failed announce keeps Insecure");

    // The codes: the first says where it is, a repeat says nothing, a different one says it changed.
    Begin(c, "m", kPort, false, false);
    AnnounceBegin(c, "m", false, false);
    Out o = OnEvent(c, code(kA));
    check(c.state == State::Code && c.code == kA && o.changed && o.hints == kHintWhere, "the first code is told once, with where it is");
    o = OnEvent(c, code(kA));
    check(!o.changed && o.hints == kHintNone, "the same code again changes nothing and says nothing");
    o = OnEvent(c, code(kB));
    check(o.changed && o.hints == kHintChanged && c.code == kB, "a different code says it changed");

    // A lost renew answer: the pair is dropped, and a code that comes back equal to the last says nothing.
    o = OnEvent(c, lobby::HeldCodeEvent{std::string(), false, false, lobby::Reach::Unknown});
    check(o.changed && c.state == State::Getting && c.code.empty(), "a lost renew answer is Getting with no code");
    o = OnEvent(c, code(kB));
    check(c.state == State::Code && o.hints == kHintNone, "the code the master kept, equal to the last, says nothing");
    OnEvent(c, lobby::HeldCodeEvent{std::string(), false, false, lobby::Reach::Unknown});
    o = OnEvent(c, code(kA));
    check(o.hints == kHintChanged, "the code the master swapped to, after a lost answer, says it changed");

    // The window after a lost renew: a change of the reach word is no word on the code, and a failed re-create is told as one.
    OnEvent(c, lobby::HeldCodeEvent{std::string(), false, false, lobby::Reach::Unknown});
    lobby::HeldCodeEvent reachOnly;
    reachOnly.reachOnly = true;
    reachOnly.reach = lobby::Reach::Checking;
    o = OnEvent(c, reachOnly);
    check(c.state == State::Getting && !o.changed, "a reach change in the lost-renew window does not make the state Unsupported");
    lobby::HeldCodeEvent failedTry;
    failedTry.answerOk = false;
    failedTry.failure = lobby::HeldFailure::Unreachable;
    o = OnEvent(c, failedTry);
    check(c.state == State::Unreachable && o.changed, "a re-create that failed after a lost renew is Unreachable");
    failedTry.failure = lobby::HeldFailure::Refused;
    failedTry.refusedWord = "build-too-old";
    OnEvent(c, failedTry);
    check(c.state == State::Refused && c.refusedWord == "build-too-old", "a re-create the master refused is Refused, with its word");
    check(ViewOf(c, true, false).canRetry && ViewOf(c, true, false).refusedWord == "build-too-old" && !ViewOf(c, false, false).canRetry,
          "Refused offers Retry with something to run, and says the word");
    o = OnEvent(c, code(kB));
    check(c.state == State::Code && c.refusedWord.empty(), "a code after a refusal is a Code, and the word is gone");
    // A refusal that comes while a code is held: the page leaves the dead code for the refusal, and offers Retry.
    lobby::HeldCodeEvent refusedHeld;
    refusedHeld.answerOk = false;
    refusedHeld.failure = lobby::HeldFailure::Refused;
    refusedHeld.refusedWord = "blocked";
    o = OnEvent(c, refusedHeld);
    check(o.changed && c.state == State::Refused && c.code.empty() && ViewOf(c, true, false).canRetry && !ViewOf(c, true, false).canRenew,
          "a refusal with a code held is Refused, with no code, and Retry is offered");

    // Two publishers, two orders: an older event is dropped.
    Begin(c, "m", kPort, false, false);
    lobby::HeldCodeEvent newer = code(kB), older = code(kA);
    newer.seq = 9;
    older.seq = 8;
    OnEvent(c, newer);
    check(!OnEvent(c, older).changed && c.code == kB, "an event older than the last applied is dropped");
    Begin(c, "m", kPort, false, false);
    lobby::HeldCodeEvent reachLater;
    reachLater.reachOnly = true;
    reachLater.reach = lobby::Reach::Checking;
    reachLater.seq = 6;
    OnEvent(c, reachLater);
    lobby::HeldCodeEvent codeEarlier = code(kA);
    codeEarlier.seq = 5;
    OnEvent(c, codeEarlier);
    check(c.state == State::Code && c.code == kA, "a code event older than a reach-only one still sets the code");

    // An answer without a code, and the ways an announce fails.
    Begin(c, "m", kPort, false, false);
    OnEvent(c, code(std::string()));
    check(c.state == State::Unsupported, "an answer with no code is Unsupported");
    Begin(c, "m", kPort, false, false);
    Failed(c, Failure::Unreachable, std::string());
    check(c.state == State::Unreachable, "an announce nobody answered is Unreachable");
    Failed(c, Failure::Refused, "blocked");
    check(c.state == State::Refused && c.refusedWord == "blocked", "a refusal is its own state, with the master's word");
    Failed(c, Failure::ServicesOff, std::string());
    check(c.state == State::ServicesOff && c.refusedWord.empty(), "an announce refused for services is ServicesOff");

    // The offers follow the state and the switch.
    Begin(c, "m", kPort, false, false);
    OnEvent(c, code(kA));
    check(ViewOf(c, false, false).canRenew && !ViewOf(c, true, false).canRetry, "a Code offers New code and no Retry");
    ServicesChanged(c, true);
    check(c.untilGameEnds && !ViewOf(c, true, true).canRenew, "services off keeps the code until the game ends and offers no renew");
    ServicesChanged(c, false);
    check(!c.untilGameEnds && ViewOf(c, false, false).canRenew, "services on again offers New code again");
    Failed(c, Failure::Unreachable, std::string());
    ServicesChanged(c, true);
    check(c.state == State::ServicesOff, "a failure being retried is the services-off line once the switch is off");
    Failed(c, Failure::Refused, "blocked");
    ServicesChanged(c, true);
    check(c.state == State::ServicesOff && c.refusedWord.empty(), "a refusal is the services-off line once the switch is off");
    ServicesChanged(c, false);
    check(c.state == State::ServicesOff, "the switch coming on leaves the line to the announce that follows");
    Failed(c, Failure::Unreachable, std::string());
    check(ViewOf(c, true, false).canRetry && !ViewOf(c, false, false).canRetry && !ViewOf(c, true, true).canRetry,
          "Unreachable offers Retry only with something to run and services on");

    // The closed-port notice: every Direct row, listed or hidden, once for each time the master finds the port closed.
    Begin(c, "m", kPort, false, false);
    OnEvent(c, code(kA));
    o = OnEvent(c, code(kA, lobby::Reach::Unreachable));
    check(o.hints == kHintReach && !o.changed, "a Direct row is told its port is closed, listed or hidden");
    check(OnEvent(c, code(kA, lobby::Reach::Unreachable)).hints == kHintNone, "the same word is not told twice");
    OnEvent(c, code(kA, lobby::Reach::Reached));
    check(OnEvent(c, code(kA, lobby::Reach::Unreachable)).hints == kHintReach, "a closed port after an open one is told again");
    Begin(c, "m", 0, false, false);
    check(OnEvent(c, code(kA, lobby::Reach::Unreachable)).hints == kHintWhere, "a NAT traversal host is not told here");
    check(Direct(c, kPort).changed && ViewOf(c, false, false).openPort == kPort,
          "a host that fell back to a Direct listen carries its port, and is told of it");
    check(OnEvent(c, code(kA, lobby::Reach::Unreachable)).hints == kHintReach,
          "a host that fell back to a Direct listen is told its port is closed");

    // An announce whose session ended between the caller's read of the generation and Host() asks nothing: a local announcer stands for
    // the shared one, and a stale `sinceGen` is a request that was never made (HostInfo::gen zero, no lobby held).
    {
        lobby::LobbyAnnouncer local;
        const lobby::HostInfo stale = local.Host("http://127.0.0.1:1", "selftest", "selftest", false, true, 100, 0, local.Generation() + 1);
        check(!stale.ok && !stale.servicesOff && stale.gen == 0 && !local.active(),
              "an announce for a session that ended before Host() asks nothing and holds no lobby");
        // The host start's path: the stamp is taken as the session begins, the end (Stop) comes before the worker's Host().
        lobby::LobbyAnnouncer started;
        const uint64_t stamp = started.Generation();
        started.Stop();
        const lobby::HostInfo ended = started.Host("http://127.0.0.1:1", "selftest", "selftest", false, true, 100, 0, stamp);
        check(!ended.ok && !ended.servicesOff && ended.gen == 0 && !started.active(),
              "a session that ended between its beginning and its announce asks nothing and holds no lobby");
    }

    // The kept announce after a failed start announce is armed for the session it was made for, and for no other. The rule alone: the
    // shared announcer and the kept announce may already belong to a session when this runs.
    static_assert(hs::SessionStillCurrent(7, 7, 0), "a start whose Host() stopped nothing");
    static_assert(hs::SessionStillCurrent(8, 7, 8), "moved by that Host()'s own Stop() only");
    static_assert(!hs::SessionStillCurrent(9, 7, 8), "an end came after that Host()");
    static_assert(!hs::SessionStillCurrent(8, 7, 0), "an end came before Host(), which was refused");

    // The port: a Direct begin carries it and is published whatever the state, a NAT traversal one has none, an announce step keeps
    // it, a fallback sets it and the end drops it.
    Core p;
    check(Begin(p, "m", kPort, false, false).changed && p.state == State::Empty && ViewOf(p, false, false).openPort == kPort,
          "a Direct begin carries the port and is told with no change of state");
    AnnounceBegin(p, "m", false, false);
    check(ViewOf(p, false, false).openPort == kPort, "an announce step keeps the port");
    End(p);
    check(ViewOf(p, false, false).openPort == 0, "the end clears the port");
    check(!Direct(p, kPort).changed && p.openPort == 0, "a fallback after the end sets no port");
    Begin(p, "m", 0, true, false);
    check(ViewOf(p, false, false).openPort == 0, "a NAT traversal begin has no port");
    AnnounceBegin(p, "m", true, false);
    check(ViewOf(p, false, false).openPort == 0, "an announce step invents no port");
    check(Direct(p, kPort).changed && p.state == State::ServicesOff && ViewOf(p, false, false).openPort == kPort,
          "a fallback with services off is told, with its port");

    // The end and a late event.
    check(End(c).changed && c.state == State::Empty && !c.active && c.code.empty(), "the end drops the state and the code");
    check(!OnEvent(c, code(kA)).changed && c.state == State::Empty, "a late answer after the end changes nothing");

    // No log line carries a code: not a character of it, in any state's line.
    bool clean = true;
    for (const State s : {State::Empty, State::Getting, State::ServicesOff, State::Unreachable, State::Unsupported, State::Insecure, State::Code, State::Refused}) {
        View v;
        v.state = s;
        v.code = kA;
        v.renewBusy = true;
        v.untilGameEnds = true;
        const std::string line = StateLine(v);
        for (size_t i = 0; i + 4 <= kA.size(); ++i)
            if (line.find(kA.substr(i, 4)) != std::string::npos) clean = false;
    }
    check(clean, "no state's log line holds a piece of the code");
    passed = pass == total;
    if (passed) UE_LOGI("host_code selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("host_code selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace coop::host_code
