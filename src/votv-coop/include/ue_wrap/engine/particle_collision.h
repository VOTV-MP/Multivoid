// ue_wrap/engine/particle_collision.h -- which thread computes the particles that collide with the world.
//
// The engine computes a particle system on a worker thread, and a system whose particles collide traces against the
// physics scene there. At the end of the physics step the game thread moves the simulated objects with that scene locked
// for writing, and the overlap events of the move run Blueprints under the lock. One that stops or destroys a particle
// component then waits for its worker, the worker waits for the lock, and the game stands for good: a burning piece that
// falls into water did it.
//
// The engine asks every module of a system whether it can be ticked off the game thread and keeps a system on the game
// thread when one says no. Only the collision module traces, and it says yes unless its particles push the objects they
// hit. Its virtual function is replaced by the one the engine's own parameter modules answer no with, so the colliding
// systems stay on the game thread and every other one keeps its worker.

#pragma once

namespace ue_wrap::particle_collision {

// Points the collision module's answer at the engine's own "no", found in the class default objects' function tables by
// what the three functions do. Once a process, as early as the class default objects exist: a system that was ticked
// before keeps the answer it got. False, with one error line, when the place was not found once or could not be written.
// Any thread.
bool KeepOnGameThread();

}  // namespace ue_wrap::particle_collision
