// coop/content_policy/content_lanes.cpp -- see coop/content_policy/content_lanes.h.

#include "coop/content_policy/content_lanes.h"

namespace coop::content_policy::content_lanes {
namespace {

Lane g_lanes[kKindCount] = {};

}  // namespace

void Register(Kind kind, const Lane& lane) { g_lanes[static_cast<size_t>(kind)] = lane; }

void Tick(coop::net::Session& session) {
    for (const Lane& lane : g_lanes)
        if (lane.tick) lane.tick(session);
}

void SendJoin(int slot) {
    for (const Lane& lane : g_lanes)
        if (lane.sendJoin) lane.sendJoin(slot);
}

void ListEnd() {
    for (const Lane& lane : g_lanes)
        if (lane.onListEnd) lane.onListEnd();
}

void SessionEnd() {
    for (const Lane& lane : g_lanes)
        if (lane.onSessionEnd) lane.onSessionEnd();
}

void LastPeerLeft() {
    for (const Lane& lane : g_lanes)
        if (lane.onLastPeerLeft) lane.onLastPeerLeft();
}

void Row(coop::net::ReliableKind kind, int senderSlot, bool isClient, const void* payload, size_t len) {
    for (const Lane& lane : g_lanes)
        if (lane.onRow && lane.rowKind == kind) lane.onRow(kind, senderSlot, isClient, payload, len);
}

}  // namespace coop::content_policy::content_lanes
