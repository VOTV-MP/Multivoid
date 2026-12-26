// coop/player/plate_lift.h -- how high a remote player's nameplate stands over the head bone of the skin they wear.
//
// The lift is Dr. Kel's 33 cm plus how much more of the worn mesh stands over its head bone than of his: the top of the
// mesh's imported bounds less the bone's height, both in the reference pose, times the body component's world scale. It is
// held between 33 and 90 cm; a skin that cannot be measured keeps 33. His pair is read off a body
// still wearing the game's own mesh. Game thread.

#pragma once

#include <string>

namespace coop::plate_lift {

inline constexpr float kBaseCm = 33.f;   // the lift over Dr. Kel's head bone
inline constexpr float kMaxCm = 90.f;

// What one worn skin measures: how much of its mesh stands over its head bone, in the mesh's own units, and the body
// component's world scale. A zero scale: not measured.
struct Worn {
    float above = 0.f;
    float scale = 0.f;
};

// Reads Dr. Kel's pair off a body component that wears the game's own mesh. The first read that works holds for the process.
void NoteNativeBody(void* bodyComponent);

// Measures the skin just put on a body and says its line.
Worn Measure(void* bodyComponent, const std::string& skin);

// The plate's lift over the head bone for a worn skin, cm. No engine call.
float LiftCm(const Worn& worn);

}  // namespace coop::plate_lift
