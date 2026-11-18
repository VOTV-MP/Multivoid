// coop/dev/building_state_drill.h -- [dev] the building state drill's setting: the host's walls and posters are born,
// changed and removed on every client, and a client cannot change one itself. Ini building_state_drill / env
// VOTVCOOP_BUILDING_STATE_DRILL, on every peer of the run. The building lane reads the arm where a red skips one step of
// it, and the wire kind's receive edge accepts a `mark` op (coop/building/building_state.h) only while the drill is on.
// Values: off | green | birth_off (the host sends no birth) | xform_off (the client spawns at the origin) | record_off (the
// host sends no state) | crack_off (the client writes no crack) | inert_off (a client's damage runs) | destroy_off (the host
// sends no destroy) | replay_state_off (the join replay sends no state). Game thread.

#pragma once

#include <cstdint>

namespace coop::dev::building_state_drill {

// The drill's setting, read once: Off, Green (judge the lane as built), or a red that skips one step of it.
enum class Arm : uint8_t { Off, Green, BirthOff, XformOff, RecordOff, CrackOff, InertOff, DestroyOff, ReplayStateOff };
Arm CurrentArm();

}  // namespace coop::dev::building_state_drill
