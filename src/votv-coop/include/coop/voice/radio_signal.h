// coop/voice/radio_signal.h -- how much of a walkie-talkie's signal the way to the radio tower costs, by where a player stands:
// 0 at the tower, 1 at the map's fence whichever way it is walked to, more behind it. The fence is a square and the tower stands
// off its middle, so a plain distance would silence one side of the map before another. A visited map lies far under the world,
// and there all of it is lost. What a loss sounds like is coop/voice/radio_fx. Pure arithmetic.

#pragma once

namespace coop::voice {

struct RadioField {
    bool  known = false;   // off: no tower or no fence was read in this world, and distance costs nothing
    float towerX = 0, towerY = 0;
    float minX = 0, maxX = 0, minY = 0, maxY = 0;   // the fence
    float floorZ = 0;      // under it a player is out of this world
};

float RadioLossAt(const RadioField& field, float x, float y, float z);

// Logs "radio_signal selftest: ALL PASS"; the boot runs it with the other pure ones.
bool RunRadioSignalSelftest();

}  // namespace coop::voice
