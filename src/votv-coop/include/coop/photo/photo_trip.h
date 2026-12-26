// coop/photo/photo_trip.h -- the Photography Plus photograph that is taken on another level, in a session.
//
// The mod notes the save a player leaves by, when it sees the game pause before the travel, and gives the photograph back in
// the world whose save has that name. In a session neither holds. The pause is undone (coop/session/pause_guard) before the
// mod's own look at it, so nothing is noted. And a client's save is a copy named after its process: back in the session its
// copy of the mod adds the photograph to an album and a progress the host's then replace.
//
// So the mod is told of the pause here, on every peer. A client's trip is noted under the host's key in place of the copy's
// name, which no save has, and the photograph is given back by this module once the host's album and progress are in: as a
// picture of this player's own, with the mod's own entry for it and the quest's step, each asked of the host as ever.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::photo_trip {

void Install(coop::net::Session* session);

// pause_guard: the world reads paused and is about to run again.
void OnPauseUndone();

// Each game tick: CLIENT, once a session: a photograph brought back to this host.
void Tick();

void OnDisconnect();

// [dev] The picture as the mod keeps it, the look repeated, and the drill's red: the mod is not told of the pause.
std::wstring DevAsText(const std::vector<uint8_t>& bytes);
void DevLookAgain();
void DevSetOff(bool off);

}  // namespace coop::photo_trip
