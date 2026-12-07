// coop/interactables/generator_gate.h -- a portable generator's two verbs on a client: asked of the host, never run alone.
//
// The generator's fuel and its switch are the host's (coop/interactables/generator_sync). A client's copy lets its own tick
// burn the fuel it was given, from the same fuel and switch the host burns from, so no stream is owed it; the other three
// ways its copy could change on its own are taken at the script gate on an active client session:
//   the fuel box's begin-overlap (a can lying in the box)  -- refused: the host's copy takes the can
//   gascanFuel, a player's pour                            -- run on the copy as the game wrote it (the can drains
//                                                             inside the body), the fuel it gained asked of the host
//   actionOptionIndex, action 8, the switch                -- refused, and the state wanted asked of the host
// A refused ask is answered by the host's state, which sets the copy back.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::generator_gate {

// Register the watches, once for the process, ahead of a joining client's world load. A watch that did not register is said
// in one ERROR line. The refusals read the session spawn_authority holds. Any thread.
void Install(coop::net::Session* session);

// Once the registered watches have all settled, a row that settled dead is said in one WARN, naming what a client generator
// then runs on its own. A settled gate asks nothing. Game thread, from the generator lane's tick.
void SettleWatches();

// Session end: say what the gate did this session and start the counts again from zero (the watches stay registered).
void OnDisconnect();

}  // namespace coop::generator_gate
