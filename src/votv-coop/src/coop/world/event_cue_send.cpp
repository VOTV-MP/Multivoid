// coop/world/event_cue_send.cpp -- see coop/world/event_cue_send.h.

#include "coop/world/event_cue_send.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include <atomic>

namespace coop::event_cue_send {
namespace {
std::atomic<coop::net::Session*> g_session{nullptr};
}  // namespace

void SetSession(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

bool SendTo(const coop::net::EventCuePayload& p, int slot) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return false;
    if (slot < 0) return s->connected() && s->SendReliable(coop::net::ReliableKind::EventCue, &p, sizeof(p));
    return s->SendReliableToSlot(slot, coop::net::ReliableKind::EventCue, &p, sizeof(p));
}

}  // namespace coop::event_cue_send
