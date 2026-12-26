// coop/content_policy/content_lanes.h -- what the session's and the dispatcher's seams run for each kind of custom
// content, so that neither names a kind's module: a kind registers one lane from its own Install, and each seam walks
// the lanes in Kind order. A null member means the kind has nothing at that seam.
//
// Registered at boot, before the pump starts; walked on the game thread.

#pragma once

#include "coop/content_policy/content_kind.h"
#include "coop/net/protocol.h"

#include <cstddef>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_policy::content_lanes {

struct Lane {
    void (*tick)(coop::net::Session& session) = nullptr;  // each tick, before content_fetch's
    void (*sendJoin)(int slot) = nullptr;                 // host: a joiner's world is up, ahead of the host list's word
    void (*onListEnd)() = nullptr;                        // guest: the host has announced every file it offers
    void (*onSessionEnd)() = nullptr;                     // the session ended, on either side
    void (*onLastPeerLeft)() = nullptr;                   // host: the last guest left
    coop::net::ReliableKind rowKind{};                    // the one message kind onRow takes
    void (*onRow)(coop::net::ReliableKind kind, int senderSlot, bool isClient, const void* payload, size_t len) = nullptr;
};

void Register(Kind kind, const Lane& lane);

void Tick(coop::net::Session& session);
void SendJoin(int slot);
void ListEnd();
void SessionEnd();
void LastPeerLeft();
// A message of the kind a lane takes; that lane's module judges its way, sender, length and content.
void Row(coop::net::ReliableKind kind, int senderSlot, bool isClient, const void* payload, size_t len);

}  // namespace coop::content_policy::content_lanes
