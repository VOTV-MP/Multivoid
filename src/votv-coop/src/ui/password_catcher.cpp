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
};
std::mutex g_mu;
Recorded   g_recorded;
Ask        g_ask;
bool       g_askPending = false;

// join_progress::SetRefusalListener: called from inside Fail and RefuseJoin before the notice is stashed. True consumes the
// refusal. It records and returns; the window opens on the menu tick, since the engine is the game thread's.
bool OnRefusal(coop::net::EndReason code) {
    using coop::net::EndReason;
    const bool wrong = code == EndReason::WrongPassword;
    if (!wrong && code != EndReason::PasswordMissing && code != EndReason::PasswordRequired) return false;
    const sm::JoinAttempt attempt = sm::CurrentJoinAttempt();
    if (attempt.route != sm::JoinRoute::DirectScreen) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    g_recorded = Recorded{wrong, attempt.address, true};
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
        g_ask = Ask{in.address, Line(in.wrong)};
        g_askPending = true;
    }
    UE_LOGI("password-catcher: %s refusal consumed before the stash -- the direct window reopens for %s",
            in.wrong ? "wrong password" : "password needed", in.address.c_str());
    return true;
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
