// coop/dev/engine_holes_drill.h -- [dev] drill: holes the engine's own behaviour leaves that a player can meet (ini
// engine_holes_drill=off|on / env VOTVCOOP_ENGINE_HOLES_DRILL; BOTH peers, one guest). The GUEST runs the legs on the
// host's body and says each as `engine-holes: <leg> PASS|FAIL|INVALID <numbers>`: settings (a settings apply with hide
// playermodel on changes no value of the other player's two bodies), timers (none of a mainPlayer's five BeginPlay timers
// is active on the other body), slot (the other body's Mesh slot refreshes bones always), held (W released under a modal
// window over the world stops the walk), and last exit (the game's own Exit body). The HOST judges exit from how the
// guest's slot closed, "left" or a lost connection, and says the one verdict, `rig: VERDICT engine-holes`, with every
// leg's answer. The guest's exit is the run's end: its process quits.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::engine_holes_drill {

// Opens the marker door when the row is on, before any peer's marker can arrive.
void Install();

// Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The peers left: a key the held leg holds is released and its window closed. The host's run is kept, since it judges
// the guest's leaving after this edge.
void OnDisconnect();

}  // namespace coop::dev::engine_holes_drill
