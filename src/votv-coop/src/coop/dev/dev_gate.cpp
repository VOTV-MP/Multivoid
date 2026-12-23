// coop/dev/dev_gate.cpp -- see coop/dev/dev_gate.h.

#include "coop/dev/dev_gate.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/local_grants.h"

#include <atomic>

namespace coop::dev_gate {
namespace {
std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool> g_devKeys{false};
}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

bool Allowed() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return true;  // solo / no session: dev tools are fine
    return s->role() == coop::net::Role::Host;
}

void ReadDevKeys() {
    g_devKeys.store(coop::config::MasterEnabled() && coop::config::ResolveFlag(::coop::config_registry::rows::devkeys),
                    std::memory_order_release);
}

bool DevKeysOn() {
    return g_devKeys.load(std::memory_order_acquire) && (Allowed() || coop::session::local_grants::AnyDevLocal());
}

}  // namespace coop::dev_gate
