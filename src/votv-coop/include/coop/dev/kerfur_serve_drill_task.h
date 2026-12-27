// coop/dev/kerfur_serve_drill_task.h -- the task of the day the Omega serve drill's leg D needs. A fresh game has none,
// and an Omega that takes a disc with no dish to carry it to leaves its job and tosses the disc out within a second, so
// neither the disc it holds nor the job that refuses a second press can be read. Not for any other file.

#pragma once

namespace coop::dev::kerfur_serve_drill::disc {

// Make today's task and set it, by the two calls the game's own day roll makes (daynightCycle's createNewTask, then
// lib's setTaskNew, which also mails it), and read it back: at least one required dish must be a dish of the map, which
// is what the Omega's findTask asks for. Null when it holds, else what is missing. It changes this world's save object,
// which reaches a save slot only if the game saves. Host, game thread.
const char* GiveTaskOfDay();

}  // namespace coop::dev::kerfur_serve_drill::disc
