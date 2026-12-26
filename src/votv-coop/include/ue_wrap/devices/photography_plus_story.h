// ue_wrap/devices/photography_plus_story.h -- what the Photography Plus mod's ModActor_C keeps in fields of its own and in no
// saved value: the place its photo task is judged against, and the switches its tick starts the story's events by.
//
// Engine-wrapper layer (principle 7): no network, no idea whose they are. Game thread throughout.

#pragma once

#include <cstdint>

namespace ue_wrap::photography_plus {

// What the laptop's camera page measures the day's task against. The mod works it out from its own tables when it starts and
// when it rolls a task, and saves none of it.
struct TaskView {
    uint8_t kind = 0;            // dailyTaskObjectType: 0 an object, 1 a wind turbine, 2 a landscape
    float   maxDistance = 0.f, minDistance = 0.f, minAccuracy = 0.f;
    float   object[3] = {}, aim[3] = {};
    float   corner1[3] = {}, corner2[3] = {}, land[3] = {}, landAim[3] = {};
    bool    turbine = false;     // `axis` is where componentToPhotograph, a turbine's hub, stands
    float   axis[3] = {};
};

// False when the mod is absent or a field is not there.
bool ReadTaskView(TaskView& out);

// Writes the fields; the turbine is the one whose hub stands nearest `axis`. False as above.
bool WriteTaskView(const TaskView& v);

// Lowers the switches by which the ModActor's own tick starts a story event or a letter of one. Returns how many stood.
int LowerStorySwitches();

// Runs a function of `obj` that takes nothing. False when it has none or the call failed.
bool RunStep(void* obj, const wchar_t* fn);

}  // namespace ue_wrap::photography_plus
