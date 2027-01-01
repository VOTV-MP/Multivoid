// coop/world/spooker_sync.h -- the prop that flies at a player is one for all (HOST).
//
// The level's spooker_C calls `launch` every 5 to 30 s: one random prop round player 0's camera gets an impulse at that
// camera if it is taller than wide, was not drawn for a second (or by a 2 % roll) and player 0 is moving. Each machine has
// the spooker, so only the host's rolls (coop/world/spawn_authority refuses a client's), around one player picked as a
// lightning roll's is (coop/world/storm_target): the rate stays one world's. For a guest, the spooker's camera reads
// answer the guest's puppet (coop/creatures/served_player) and its `vel` is the puppet's speed, for that one call. A push
// is applied only to a prop the host then streams (coop/props/prop_drive_host), and never to one that guest looks toward
// (coop/player/guest_view), since the body's own "not drawn" asks the host's screen. With no guest in, the roll is the
// game's own. MTA's pickup respawn is a server's roll told to every joined player (CMapManager.cpp:684-700,
// CPickup.cpp:332-380); here it is thrown round one picked player and only what it moved is streamed, the prop being all
// the others see of it.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::spooker_sync {

inline constexpr float kLaunchRadiusCm = 10000.f;  // launch's own sphere round the camera

// Store the session and register the watch, once. After served_player::Install. Game thread.
void Install(coop::net::Session* session);

// Session end. Game thread.
void OnDisconnect();

// What became of a roll's push. None: the roll pushed nothing.
enum class Push : uint8_t { None, Flew, InView, NotStreamed };

// The last roll with a guest in: the slot it was thrown around, the prop it came to push (null for none), what became
// of the push, and where the prop stood as the push came, before it moved (empty for none, or for a place unread).
struct Roll {
    uint8_t slot = 0;
    void*   prop = nullptr;
    Push    push = Push::None;
    std::optional<ue_wrap::FVector> from;
};

// HOST, a drill's: the last roll. Game thread.
Roll DevLastRoll();

// HOST, a drill's: the next roll is thrown around `slot` instead of a picked one. Game thread.
void DevForceNextPick(uint8_t slot);

}  // namespace coop::spooker_sync
