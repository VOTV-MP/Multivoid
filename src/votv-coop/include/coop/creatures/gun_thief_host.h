// coop/creatures/gun_thief_host.h -- the Ariral that steals the gun is the host's, and it takes a guest's gun as
// it can be taken.
//
// event_arirStealsGun_C rolls it on every peer. The guests' births are refused (coop/world/shared_births), the host's
// is mirrored by the creature lane, and its graph has no notion of a second player: a gun that lies in the world it
// pulls to its hand, which the guests see (coop/creatures/creature_carry); one in a guest's hand it asks them to let
// go of (coop/creatures/let_go_request); one a guest carries by E it waits for; it walks after whoever carries either
// off; and at its end it destroys neither a guest's hand mirror nor a gun a guest holds that it never had. Its one
// punch reaches a guest through the player-damage lane, and what its fists shove is streamed
// (coop/creatures/creature_shove). A host alone plays the plain game.
//
// Coop layer; game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

namespace coop::net { class Session; }

namespace coop::gun_thief_host {

// The graph watch, once per process; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// Host: each thief that waits beside a gun a guest holds, judged again twice a second. Costs one size check when
// nothing is noted of any thief. Game thread.
void Tick();

// The run noted to be finished is dropped; at the session's end a waiting thief goes on as in a game alone, and the
// states go. Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// Whether `thief` has given the gun up: it walks off when its next walk to the gun fails. For a drill. Game thread.
bool GivesUp(void* thief);

// Whether `thief` stands waiting beside a gun a guest holds. For a drill. Game thread.
bool Waits(void* thief);

}  // namespace coop::gun_thief_host
