// coop/world/lake_glow_sync.h -- the lake glow is one for every player.
//
// The gamemode's `ticker_lakemonsert` rolls it every 15 to 20 minutes: on a full-moon night from day 7 one chance in four
// turns the glow on, and outside those hours the same chance turns it off. Every machine rolled its own.
// HOST: its roll stands, and each change its glow's SetActive makes is sent (EventCue 183, x = 1 on, 0 off). CLIENT: the
// roll is refused (coop/world/spawn_authority) and the glow takes the host's state through its own SetActive. A joiner is
// sent the state at its world-ready. The pull is each player's own: a puppet's touch of the pull box is refused
// (coop/player/puppet_identity), so a machine's glow drags its own player alone. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::lake_glow_sync {

// The EventCue id; the cue registry's ids are append-only.
inline constexpr uint32_t kCueLakeGlow = 183;

void Install(coop::net::Session* session);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: the state, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::lake_glow_sync
