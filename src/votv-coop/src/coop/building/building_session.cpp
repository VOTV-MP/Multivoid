// coop/building/building_session.cpp -- see coop/building/building_session.h.

#include "coop/building/building_session.h"

#include "coop/net/session.h"

#include <atomic>

namespace coop::building_session {
namespace {

std::atomic<coop::net::Session*> g_session{nullptr};

}  // namespace

void Keep(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

coop::net::Session* ActiveSession(coop::net::Role role) {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected() && s->role() == role) ? s : nullptr;
}

}  // namespace coop::building_session
