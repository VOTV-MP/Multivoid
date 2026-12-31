// coop/net/host_arrivals.h -- running totals of what the drain has handed over from the host (slot 0), by lane. A client whose ask
// got no answer says how much arrived since it was sent: the join gate holds the ordered lane (but for the join's own snapshot)
// and never the fast one. A reader keeps its own baseline and subtracts. Game thread only.

#pragma once

#include "coop/net/protocol.h"  // ReliableKind

#include <cstdint>

namespace coop::net {

struct HostArrivals {
    uint32_t ordered = 0;   // the ordered lane's messages
    uint32_t joinOwn = 0;   // those of them inside a join snapshot's bracket, SnapshotBegin to SnapshotComplete
    uint32_t fast = 0;      // the fast lane's
};

// The drain's call for every message it takes; a message from another sender than the host counts for nothing.
void NoteDrained(int senderSlot, ReliableKind kind);

HostArrivals ArrivalsFromHost();

// A new session has no bracket open. Called as the session starts, ahead of its first message, on the thread that starts it.
void ResetArrivalBracket();

}  // namespace coop::net
