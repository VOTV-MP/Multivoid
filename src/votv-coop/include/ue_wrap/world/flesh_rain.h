// ue_wrap/world/flesh_rain.h -- the flesh rain event (event_fleshRain_C). The day cycle's hour pulse spawns one at the
// origin by chance, no field written; its begin play sets the event on, and after 5 s plays two 2D sounds and a camera
// shake at GetPlayerCameraManager(0)'s place, then after 5 s more walks its counter `i` down, one step per 0.2 s, each
// step a garbage clump (chip type 5, a 120 s life) 100 m above a random point within 150 m of that camera. Below 0 it
// sets the event off and destroys itself. Engine access only. Game thread.
#pragma once

#include <cstdint>
#include <vector>

namespace ue_wrap::flesh_rain {

// The split spawn at the origin, as the day cycle makes it: Begin returns the actor before its begin play, or null;
// Finish runs its begin play. False when the spawn failed.
void* Begin();
bool Finish(void* rain);

// The clumps a rain still has to drop, its counter. Written 0, a rain plays what is left of its intro and ends by its own
// script. Left is -1, and SetLeft false, when the counter cannot be reached.
int32_t Left(void* rain);
bool SetLeft(void* rain, int32_t clumps);

// The rain's save mark, the `skipSave` of its actor_save_C parent, which the game's ignoreSave answers: on, the game's save
// leaves the rain out. A loaded rain runs its begin play again with a full counter. Written between Begin and Finish. False
// when it cannot be written.
bool WriteSkipSave(void* rain, bool on);

// Every live rain in this world.
std::vector<void*> Live();

}  // namespace ue_wrap::flesh_rain
