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
    const bool password = wrong || code == EndReason::PasswordMissing || code == EndReason::PasswordRequired;
    const sm::JoinAttempt attempt = sm::CurrentJoinAttempt();
    const bool fromCode = attempt.route == sm::JoinRoute::CodeScreen;
    if (fromCode && !password) {
        // The code join ended some other way, which the dialog answers; the code the window kept is no longer wanted.
        std::lock_guard<std::mutex> lk(g_mu);
        g_codeSpent = true;
        return false;
    }
    if (!password) return false;
    if (attempt.route != sm::JoinRoute::DirectScreen && !fromCode) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    g_recorded = Recorded{wrong, attempt.address, true, fromCode};
    return true;
}

}  // namespace

void Install() {
    static const bool installed = [] {
        if (!coop::dev::direct_password_drill::CatcherOff()) coop::join_progress::SetRefusalListener(&OnRefusal);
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
        g_ask = Ask{in.address, Line(in.wrong), in.code};
        g_askPending = true;
    }
    if (in.code)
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
