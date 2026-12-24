// coop/session/frame_step.h -- the frames between two session ticks: what is shown moves on them too.
//
// The session tick runs at most sixty times a second, so on a faster game everything it moves would stand still on
// the other frames. Those frames run the moving steps alone: no packet is taken, nothing is sent, judged, spawned,
// destroyed, announced or counted down, and every step reads a wall clock, so more calls change no result.
// As in reference/source-sdk-2013/src/game/client/cdll_client_int.cpp:2156 and reference/mtasa-blue/Client/mods/deathmatch/logic/CClientPed.cpp:2873.
// Left out, small, slow or mixed with judging: drone, roaches, dishes, printer heads, vent swing, shot copies, desk
// cursor; and a prop in another player's hand has no step between its packets.

#pragma once

namespace coop::net { class Session; }

namespace coop::frame_step {

// The session tick's word on whether the frames after it may move what is shown: shut at its start, so an early
// return leaves it shut, and open at its end in a world the session is not leaving. A change of world shuts it too.
// Game thread.
void NoteTick(bool mayStep);

// One frame without a tick, in the tick's order: the driven props, the creature and world-actor copies, the trash
// clumps, then the players' bodies. Returns unless open and the session runs. Game thread.
void Run(coop::net::Session& session);

}  // namespace coop::frame_step
