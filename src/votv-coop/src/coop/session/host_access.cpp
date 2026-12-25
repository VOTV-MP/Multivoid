// coop/session/host_access.cpp -- see coop/session/host_access.h. MTA's setServerPassword changes one string and kicks
// nobody, and each join reads it afresh (CStaticFunctionDefinitions.cpp:10548-10556, CGame.cpp:1788); the list's
// entry follows at its next push. Here the master hears of a change at the next beat, which is asked for at once.

#include "coop/session/host_access.h"

#include "coop/dev/access_red.h"  // [dev] the access drill's red on the beat
#include "coop/net/session.h"
#include "coop/session/host_state.h"
#include "coop/session/session_manager.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::host_access {

namespace {

// Atomic: the lobby's heartbeat thread reads it through BeatLocked.
std::atomic<net::Session*> g_session{nullptr};
void (*g_onChanged)() = nullptr;  // game thread only

// The session while it runs as a host and its value is seeded; null otherwise. A client's start unseeds, so a client's
// session is never taken for a host's.
net::Session* Hosting() {
    net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->Access().Seeded() ? s : nullptr;
}

// The heartbeat thread's source of the beat's `locked`: no value outside a running hosting, never "open". The lobby and
// its first beats exist before the session starts, and a false there would unlock a locked row in the list.
std::optional<bool> BeatLocked() {
    if (coop::dev::access_red::BeatStruck()) return std::nullopt;  // [dev] the beat says nothing of the lock
    net::Session* const s = Hosting();
    if (!s) return std::nullopt;
    return s->Access().Locked();
}

}  // namespace

void Install(net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::session_manager::SetLockedSource(&BeatLocked);
}

std::optional<net::LobbyAccess::Value> Now() {
    net::Session* const s = Hosting();
    if (!s) return std::nullopt;
    return s->Access().Current();
}

bool Change(const std::string& password) {
    net::Session* const s = Hosting();
    if (!s) return false;
    if (!s->Access().Set(password)) return true;
    const bool locked = !password.empty();
    coop::host_state::SetArmedLocked(locked);
    coop::session_manager::RequestLobbyBeat();
    UE_LOGI("host_access: the password changed -- now asks for a password: %s", locked ? "yes" : "no");
    if (g_onChanged) g_onChanged();
    return true;
}

void SetOnChanged(void (*fn)()) { g_onChanged = fn; }

}  // namespace coop::host_access
