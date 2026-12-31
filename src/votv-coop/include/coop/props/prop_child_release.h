// coop/props/prop_child_release.h -- a jointed child waits for its parent. A dragged door (a lid, a hatch) is
// jointed to the actor it hangs from, and a free, simulating child on a kinematic parent that is still moving is
// dragged by it. When the door's release arrives while the driven-prop stream still has the parent parked and
// interpolating, the door stays parked at its release pose and is let go the moment the parent is (its End applied, or a
// hand taking it) or once the parent's copy stands still: a parent's End waits for its body to sleep, and a body with a
// door on its hinge can stay awake for minutes. One still moving after kChildWaitMs releases the door anyway. Game
// thread, every function.

#pragma once

#include <cstdint>

namespace coop::prop_child_release {

// A failure bound, never a wait the design relies on: the parent's End or its standing still is the release.
constexpr uint64_t kChildWaitMs = 10000;

// `door` (already parked, at its release pose) is let go after `parent` is. The pose is read from the door now.
// A door already waiting takes the new parent and pose.
void Defer(void* door, void* parent);

// The door is released with its parent not parked: any wait it still had is stale and ends.
void Forget(void* door);

// The driven-prop stream gave `parent` up: every door waiting on it is placed at its recorded pose and unparked,
// after the parent. A door a hand holds meanwhile is not touched; its wait just ends.
void OnParentReleased(void* parent);

// Per tick: a wait whose door or parent died ends, one whose parent stood still for prop_drive_rules::kRestMs releases
// its door, and so does one past kChildWaitMs (WARN).
// Nothing to do, and nothing allocated, while no door waits.
void Tick(uint64_t nowMs);

// The session ended: every door still waiting is unparked simulating, and the waits are dropped.
void OnDisconnect();

namespace dev {   // read only by src/coop/dev/ (the child release drill)
struct View {
    bool waiting = false;       // `door` waits now
    uint32_t afterParent = 0;   // doors let go so far: with their parent,
    uint32_t afterStill = 0;    // once it stood still,
    uint32_t atBound = 0;       // and at kChildWaitMs
};
View Read(void* door);
}  // namespace dev

}  // namespace coop::prop_child_release
