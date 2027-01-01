// coop/voice/radio_signal.h -- how much of a walkie-talkie's signal the way to the radio tower costs, by where a player stands:
// 0 at the tower, 1 at the map's fence whichever way it is walked to, more behind it. The fence is a square and the tower stands
// off its middle, so a plain distance would silence one side of the map before another. A signal module on a coordinate tower
// (coop/items/signal_module) is a second way: it costs a little even beside it and more with the distance, the way outside the fence
// counted several times over, and a player takes the cheapest way there is. A visited map lies far under the world, and there all of
// it is lost. What a loss sounds like is coop/voice/radio_fx. Pure arithmetic.

#pragma once

namespace coop::voice {

struct RadioField {
    bool  known = false;   // off: no tower or no fence was read in this world, and distance costs nothing
    float towerX = 0, towerY = 0;
    float minX = 0, maxX = 0, minY = 0, maxY = 0;   // the fence
    float floorZ = -1e9f;  // under it a player is out of this world, and out of reach whether or not a tower was read
    struct Place { float x = 0, y = 0; };
    static constexpr int kMaxModules = 3;
    int   modules = 0;     // the towers whose module works
    Place module[kMaxModules];
};

inline constexpr float kModuleLeast = 0.15f;       // lost beside a module
inline constexpr float kModuleReachCm = 75000.f;   // the way at which all is lost
inline constexpr float kModuleOutside = 4.f;       // what a step of it outside the fence counts for

float RadioLossAt(const RadioField& field, float x, float y, float z);

// Logs "radio_signal selftest: ALL PASS"; the boot runs it with the other pure ones.
bool RunRadioSignalSelftest();

}  // namespace coop::voice
