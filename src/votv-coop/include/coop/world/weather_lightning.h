// coop/world/weather_lightning.h -- a lightning strike is the host's, seen by every player.
//
// Every source of a strike bears lightningStrike_C from a Blueprint graph, so the strike is caught at its own begin play,
// watched at the script gate on both roles. The host sends where the strike came down (LightningStrike). On a client
// every strike, the host's copy or one its own game bore, is bolt, light, sound and flash only: the gamemode's two
// switches stop its damage to the shared world and its blast, and the host's blast crosses on its own
// (coop/world/explosion_sync). The strike destroys itself (InitialLifeSpan 10), so nothing ends it on the wire. A
// joiner is sent no strike while it loads and none is seeded: a strike is over in half a second.

#pragma once

namespace coop::net { class Session; struct LightningStrikePayload; }
namespace ue_wrap { struct FVector; }

namespace coop::weather_lightning {

// Store the session and register the begin-play watch, once. Safe to call every load tick. Game thread.
void Install(coop::net::Session* session);

// A client's copy of the host's strike, borne at the wire's location. Nothing while this player is on another map. The
// host-only sender check is the world event dispatcher's. Game thread.
void Apply(const coop::net::LightningStrikePayload& payload);

// HOST: a strike of this world's at `at`, damage and blast and all, shown to every client but `ownerSlot`, whose own game has
// shown it (-1 for none). False when none could be spawned. Game thread.
bool StrikeFor(const ue_wrap::FVector& at, int ownerSlot);

// Session end: the session pointer and the said-once latches go.
void OnDisconnect();

}  // namespace coop::weather_lightning
