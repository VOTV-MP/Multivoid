#pragma once

// The RPG pose stream's session calls (session_rpg.cpp). A friend of Session: it reads the
// connections and the per-occupant stores the other streams use.
#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net {

class Session;

struct RpgWire {
    // Game thread: authored or host-validated RPG state to one world-ready connection.
    static bool Send(Session& s, int shooter, int to, const RpgPoseBody& pose);
    // Game thread: the newest pose of one shooter's group, taken once.
    static bool Take(Session& s, int shooter, int group, RpgPoseBody& out);
    static int SampleIntervalMs(const Session& s);
    // Net thread: validate one received pose packet and store it.
    static void Store(Session& s, int shooter, const void* data, int len, uint32_t seq);
};

}  // namespace coop::net
