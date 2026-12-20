// ui/password_catcher.cpp -- see ui/password_catcher.h.

#include "ui/password_catcher.h"

#include "l10n/l10n.h"

#include "coop/dev/direct_password_drill.h"
#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"
#include "ue_wrap/core/log.h"

#include <mutex>
#include <utility>

namespace ui::password_catcher {
namespace {

namespace sm = coop::session_manager;

// What the listener recorded: the refusal it consumed and the address of the attempt it answers. Written on whatever thread
// raised the refusal, read by the next main-menu tick.
struct Recorded {
    bool        wrong = false;
    bool        own = false;    // the player typed their own game's code: no password was asked
    std::string address;
    bool        pending = false;
    bool        code = false;   // the attempt came from the Join by code window
};
std::mutex g_mu;
Recorded   g_recorded;
Ask        g_ask;
bool       g_askPending = false;
bool       g_codeSpent = false;
bool       g_listening = false;   // the refusal listener is installed (the drill's red arm leaves it off)

bool IsPasswordAsk(coop::net::EndReason code) {
    using coop::net::EndReason;
    return code == EndReason::WrongPassword || code == EndReason::PasswordMissing || code == EndReason::PasswordRequired;
}

// join_progress::SetRefusalListener: called from inside Fail and RefuseJoin before the notice is stashed. True consumes the
// refusal. It records and returns; the window opens on the menu tick, since the engine is the game thread's.
bool OnRefusal(coop::net::EndReason code) {
    if (!IsPasswordAsk(code)) return false;
    const bool wrong = code == coop::net::EndReason::WrongPassword;
    const sm::JoinAttempt attempt = sm::CurrentJoinAttempt();
    const bool fromCode = attempt.route == sm::JoinRoute::CodeScreen;
    if (attempt.route != sm::JoinRoute::DirectScreen && !fromCode) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    g_recorded = Recorded{wrong, false, attempt.address, true, fromCode};
    return true;
}

// A code join's password ask is recorded or pending, so the window is to come back for the code it kept. Caller holds g_mu.
bool CodeAskStandsLocked() { return (g_recorded.pending && g_recorded.code) || (g_askPending && g_ask.code); }

// Whether a join by code's end keeps the code the window holds, decided from the ending alone: a password refusal the listener
// answers (it is installed) reopens the window for the password, so the code stays; every other ending, the player's own game's
// included, lets it go. It reads no state the menu tick can consume first.
bool KeepsCode(const sm::CodeJoinEnd& end, bool listening) {
    return listening && end.how == sm::CodeJoinEnding::Refused && IsPasswordAsk(end.reason);
}

// session_manager's observer of a join by code's end, told once for every way it ends. A password ask keeps the code (the
// window reopens for the password); the player's own game's code reopens the window with the box cleared and a line saying
// so; any other end lets the code go, so the window empties both boxes.
void OnCodeJoinEnd(const sm::CodeJoinEnd& end) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (end.how == sm::CodeJoinEnding::OwnGame) {
        g_recorded = Recorded{false, true, std::string(), true, true};
        g_codeSpent = true;
        return;
    }
    if (!KeepsCode(end, g_listening)) g_codeSpent = true;
}

}  // namespace

void Install() {
    static const bool installed = [] {
        if (!coop::dev::direct_password_drill::CatcherOff()) {
            coop::join_progress::SetRefusalListener(&OnRefusal);
            std::lock_guard<std::mutex> lk(g_mu);
            g_listening = true;
        }
        sm::AddCodeJoinEndObserver(&OnCodeJoinEnd);
        return true;
    }();
    (void)installed;
}

bool Tick() {
    Recorded in;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_recorded.pending) return false;
        in = g_recorded;
        g_recorded = Recorded{};
        g_ask = Ask{in.address, in.own ? l10n::T("That is your own game.") : Line(in.wrong), in.code, !in.own};
        g_askPending = true;
    }
    if (in.own)
        UE_LOGI("password-catcher: the player's own game's code -- the code window reopens with its box cleared");
    else if (in.code)
        UE_LOGI("password-catcher: %s refusal consumed before the stash -- the code window reopens",
                in.wrong ? "wrong password" : "password needed");
    else
        UE_LOGI("password-catcher: %s refusal consumed before the stash -- the direct window reopens for %s",
                in.wrong ? "wrong password" : "password needed", ue_wrap::log::Addr(in.address).c_str());
    return true;
}

bool AskIsForCode() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_askPending && g_ask.code;
}

bool CodeAskStands() {
    std::lock_guard<std::mutex> lk(g_mu);
    return CodeAskStandsLocked();
}

bool TakeCodeSpent() {
    std::lock_guard<std::mutex> lk(g_mu);
    const bool spent = g_codeSpent;
    g_codeSpent = false;
    return spent;
}

bool TakeAsk(Ask& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_askPending) return false;
    out = std::move(g_ask);
    g_ask = Ask{};
    g_askPending = false;
    return true;
}

void ForgetAsk() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_ask = Ask{};
    g_askPending = false;
}

std::string Line(bool wrong) {
    return wrong ? l10n::T("Wrong password.") : l10n::T("This server needs a password.");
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
        UE_LOGE("password_catcher selftest: FAIL %s", what);
    };
    using coop::net::EndReason;
    using E = sm::CodeJoinEnding;
    // The code is kept for a password ask and for nothing else, by the ending alone.
    check(KeepsCode({E::Refused, EndReason::WrongPassword}, true), "a wrong password keeps the code");
    check(KeepsCode({E::Refused, EndReason::PasswordMissing}, true), "a missing password keeps the code");
    check(KeepsCode({E::Refused, EndReason::PasswordRequired}, true), "a required password keeps the code");
    check(!KeepsCode({E::Refused, EndReason::WrongPassword}, false), "a password ask nobody answers clears the code");
    check(!KeepsCode({E::Refused, EndReason::CodeUnknown}, true), "a code the list does not hold clears the code");
    check(!KeepsCode({E::Refused, EndReason::Timeout}, true), "a refused dial clears the code");
    check(!KeepsCode({E::Refused, EndReason::MasterUnreachable}, true), "a list fault clears the code");
    check(!KeepsCode({E::Joined, EndReason::None}, true), "a join that completed clears the code");
    check(!KeepsCode({E::Cancelled, EndReason::None}, true), "a cancel clears the code");
    check(!KeepsCode({E::OwnGame, EndReason::None}, true), "the player's own game's code clears the code");
    check(!KeepsCode({E::LinkEnded, EndReason::LinkLost}, true), "a lost link clears the code");
    check(!KeepsCode({E::LinkEnded, EndReason::WrongPassword}, true), "only a refusal keeps the code, whatever the reason");
    passed = pass == total;
    if (passed) UE_LOGI("password_catcher selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("password_catcher selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace ui::password_catcher
