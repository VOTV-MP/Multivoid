// coop/dev/class_index_parity.h -- [dev] reflection's finders, answered by the object index, against the
// object array: FindClass, FindClassDefaultObject, FindObject with a class name, FindObjectByClass,
// FindObjectsByClass, CountObjectsByClass, and InstancesWhere over every class. A pass is one frame: one
// walk of the array, then every class name the walk met and 20 names no class has are asked and compared
// with what the walk found. Two timed passes, 20 s after this peer's world is ready and 60 s after the
// first, and one in the first frame where at least 500 births are unapplied (a level load). Each ends on
// `class_index parity: classes=<n> differ=<n> namesake=<n> ms=<n> pass=<1/2|2/2|load>`; the load line says
// births=, the 2/2 line whether the load pass ran, and each name two classes share is listed by path on one
// line of the run. `namesake` counts the differences where the index's answer is, or is taken from, another
// loaded class of such a name than the walk's (it takes the newest, a walk the lowest slot), or is empty because
// the newest has no instance; every other difference is a line `class_index parity FAIL:`, and a pass is clean
// when differ equals namesake. Armed by class_index_parity=1. Game thread.

#pragma once

namespace coop::dev::class_index_parity {

// Boot, once: waits for the world's readiness milestone when the row is on.
void OnBoot();

// The frame's tail, game thread; a latched read when the row is off.
void Tick();

}  // namespace coop::dev::class_index_parity
