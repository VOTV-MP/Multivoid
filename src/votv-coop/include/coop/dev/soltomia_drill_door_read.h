// coop/dev/soltomia_drill_door_read.h -- what the Soltomia drill reads off the garage door and its keypad: the log lines and the
// door's rest and passlocks. Reads only, no state of the drill's. Dev only; game thread.

#pragma once

#include <string>

namespace coop::dev::soltomia_drill::door_read {

// The door's swing flags, key, active and superClosed, as one log line.
std::string DoorLine(void* door);

// The keypad's state as the keypad drill reads it, its code included, as one log line.
std::string KeypadLine(void* lock);

// isOpened and isMoving; false when either is unread.
bool ReadDoor(void* door, bool& opened, bool& moving);

// The first live keypad in the door's `passlocks`, or null.
void* FirstPasslock(void* door);

}  // namespace coop::dev::soltomia_drill::door_read
