// ue_wrap/actors/custom_wall.h -- engine access for customWall_C and the classes below it (the wet and the radioactive
// wall): the wall's health, and the crack its mesh shows. Two writers set that crack: the wall's own damage body writes
// health/100 through SetScalarParameterValueOnMaterials, and its load restores health/maxHealth, so a record applied to
// a damaged wall leaves a crack the damaged host does not show; SetCrack is the damage body's own write, alone.
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay, network or coop state.
// Game thread. Implementation: src/ue_wrap/actors/custom_wall.cpp.

#pragma once

namespace ue_wrap::custom_wall {

// The wall's `health` field. False when `wall` is not live or its class has no such field.
bool ReadHealth(void* wall, float& out);

// The `crack` scalar of the wall mesh's first material, once a body has made that material dynamic. False when it cannot
// be read: no mesh, or a material that is not yet a dynamic one (a wall nothing has damaged or loaded).
bool ReadCrack(void* wall, float& out);

// The `crack` scalar of the wall's mesh materials set to `value`, as the wall's damage body writes it, and nothing else:
// no sound, no emitter and no health change. The value is read back through ReadCrack's path: False when the wall has no
// mesh, the call did not run, the material is not a dynamic one, or the scalar did not take.
bool SetCrack(void* wall, float value);

}  // namespace ue_wrap::custom_wall
