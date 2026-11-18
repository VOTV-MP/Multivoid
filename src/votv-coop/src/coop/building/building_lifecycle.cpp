// coop/building/building_lifecycle.cpp -- see coop/building/building_lifecycle.h.

#include "coop/building/building_lifecycle.h"

#include "coop/net/session.h"

#include <atomic>

namespace coop::building_lifecycle {
namespace {

std::atomic<coop::net::Session*> g_session{nullptr};

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

coop::net::Session* ActiveSession(coop::net::Role role) {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected() && s->role() == role) ? s : nullptr;
}

}  // namespace coop::building_lifecycle
