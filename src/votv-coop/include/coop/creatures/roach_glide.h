// coop/creatures/roach_glide.h -- a client's roaches walk between the host's snapshots.
//
// A client's roach master is parked (coop/world/spawn_authority), so its roaches move only when a host snapshot
// lands (coop/creatures/roach_sync). Set straight onto each snapshot, a walking roach jumps a step at every one.
// The glide carries each copy from where it stands to the snapshot's pose over the time the host takes between
// snapshots, one frame at a time: the client draws the host's roach one snapshot late and never steps it. A roach
// walks walls and ceilings, so the pose is the whole rotation as well, and its turn is blended as a quaternion.
// Engine access goes through ue_wrap; this is the client's drawing only and sends nothing.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstdint>
#include <vector>

namespace coop::roach_glide {

struct Pose {
    float x = 0.f, y = 0.f, z = 0.f;           // world location
    float pitch = 0.f, yaw = 0.f, roll = 0.f;  // world rotation, degrees
};

struct Target {
    void* comp = nullptr;   // the roach's static mesh component
    ue_wrap::reflection::SlotId idx;       // its slot and serial, the liveness check
    Pose to;                // where the host's snapshot has it
};

// Start every roach of `targets` from where it stands toward its pose, to arrive `durMs` from `nowMs`. A roach
// further off than a walk (a rebuild's new copy, or a roach the host moved far) is set at its pose at once. Replaces
// any glide under way, which stops where it stands. Game thread.
void Start(const std::vector<Target>& targets, long long nowMs, long long durMs);

// Every roach set at its pose at once, the glide's off arm (roach_glide_off) and a rebuild's new copies. Game thread.
void Set(const std::vector<Target>& targets);

// Advance the glide to `nowMs`; called every frame on a client. Nothing to do once every roach has arrived. Game thread.
void Frame(long long nowMs);

// Drop the glide under way (a teardown or a rebuild). Game thread.
void Clear();

// [dev] the roach drill's glide arm: of the roaches this module moved, the frames that moved one, and how many of
// those moved it further than `bigCm` in that one frame, with the distance they covered in all and in those frames. Then
// the rotations read back (DevSampleTurns), how many were past the host's turns, and the furthest past, in degrees.
struct DevSteps {
    uint32_t steps = 0;
    uint32_t bigSteps = 0;
    float movedCm = 0.f;
    float bigMovedCm = 0.f;
    uint32_t turnsSampled = 0;
    uint32_t turnsOff = 0;
    float worstTurnDeg = 0.f;
};
// Start counting from zero, a step over `bigCm` counted big; DevRead reads the count so far. Game thread.
void DevBegin(float bigCm);
DevSteps DevRead();
// Read each roach's own rotation now against the last snapshot's: it may be as far from it as the two snapshots before
// were (a turn under way, at rest none), and `tolDeg` more. A roach is judged from its third snapshot on. Game thread.
void DevSampleTurns(float tolDeg);

}  // namespace coop::roach_glide
