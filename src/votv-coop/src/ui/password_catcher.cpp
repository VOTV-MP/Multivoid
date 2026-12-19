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

// join_progress::SetRefusalListener: called from inside Fail and RefuseJoin before the notice is stashed. True consumes the
// refusal. It records and returns; the window opens on the menu tick, since the engine is the game thread's.
bool OnRefusal(coop::net::EndReason code) {
    using coop::net::EndReason;
    const bool wrong = code == EndReason::WrongPassword;
    if (!wrong && code != EndReason::PasswordMissing && code != EndReason::PasswordRequired) return false;
    const sm::JoinAttempt attempt = sm::CurrentJoinAttempt();
    const bool fromCode = attempt.route == sm::JoinRoute::CodeScreen;
    if (attempt.route != sm::JoinRoute::DirectScreen && !fromCode) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    g_recorded = Recorded{wrong, false, attempt.address, true, fromCode};
    return true;
}

// A code join's password ask is recorded or pending, so the window is to come back for the code it kept. Caller holds g_mu.
bool CodeAskStandsLocked() { return (g_recorded.pending && g_recorded.code) || (g_askPending && g_ask.code); }

// session_manager's observer of a join by code's end, told once for every way it ends. A password ask the listener above
// consumed keeps the code (the window reopens for the password); the player's own game's code reopens the window with the box
// cleared and a line saying so; any other end lets the code go, so the window empties both boxes.
void OnCodeJoinEnd(const sm::CodeJoinEnd& end) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (end.how == sm::CodeJoinEnding::OwnGame) {
        g_recorded = Recorded{false, true, std::string(), true, true};
        g_codeSpent = true;
        return;
    }
    if (!CodeAskStandsLocked()) g_codeSpent = true;
}

}  // namespace

void Install() {
    static const bool installed = [] {
        if (!coop::dev::direct_password_drill::CatcherOff()) coop::join_progress::SetRefusalListener(&OnRefusal);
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
                in.wrong ? "wrong password" : "password needed", in.address.c_str());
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

}  // namespace ui::password_catcher
