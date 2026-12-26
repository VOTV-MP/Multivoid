// ue_wrap/actors/food.h -- a food's live condition: temperature, ripeness and use count.
//
// These live on the actor and its tick moves them. Reads and writes go straight to the fields, never through loadData,
// which reads the capturing peer's clock stamp as elapsed time. Engine-wrapper layer: no network. Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap::food {

struct Condition {
    float   temperature = 0.f;  // kelvin
    float   ripeness = 0.f;
    int32_t uses = 0;
};

// What a bite of the food adds as a foodPoison effect: `poison_delay` and `poison_strength`, floats on prop_food_C that
// only the MRE's `spawn` writes (on the one content it poisons). Zero is a food with none, which the bite's own test
// (both above 0) reads as clean. A class with its own poison fields (prop_food_poison_C: poisonStrength, poisonDelay,
// class defaults) has these two unresolved, and a food of it reads and writes nothing here.
struct Poison {
    float delay = 0.f;
    float strength = 0.f;
};

// True for prop_food_C and every class below it; the answer is kept per class.
bool IsFoodClass(void* cls);
bool IsFood(void* actor);

// Whether the game's list_food has a row under the prop's Name, the test a body that eats what a player holds makes of
// it. False for a non-prop, an unset Name, or a table that does not read. A walk of the table, for a press. Game thread.
bool HasFoodRow(void* prop);

// False when the actor is not a live food or a field did not resolve.
bool Read(void* actor, Condition& out);

// Writes the condition, and `celsius`, which the tick derives from the temperature and a copy refused its tick never derives.
bool Write(void* actor, const Condition& in);

// The poison fields, apart from the condition: a writer that knows only the condition (a hand's copy, a release) must
// not zero them. False when the actor is not a live food or its class has no such fields.
bool ReadPoison(void* actor, Poison& out);
bool WritePoison(void* actor, const Poison& in);

// What the tick paints from the temperature, for a copy whose tick is off: the steam above 50 C and, across 0 C, the
// frozen flag, the mesh's frost, the impact material, the impact's sound and the class's freezed. A frozen edge is
// painted once. It does not ignite a hot food. False when the actor is not a live food.
bool PaintLooks(void* actor);

// The steam's state and the frozen flag, as PaintLooks or the tick left them.
bool ReadLooks(void* actor, bool& steam, bool& frozen);

// A white mushroom's (prop_food_mushroom7_C) own roll to become a puffball, stopped: its BeginPlay sets a looping 180 s
// timer on Transform, which each time turns it into a prop_puffballMature_C one time in twenty and destroys it. Cleared
// with K2_ClearTimer, the inverse of the BP's K2_SetTimerDelegate on {self, Transform}, so the roll runs on one peer.
// Call it after the actor's BeginPlay. False when the clear does not resolve or the call fails. Game thread.
bool StopPuffballTransform(void* actor);

// Whether that timer is set on `actor` (K2_IsTimerActive): the host's white mushrooms are, a client's are not. Game thread.
bool PuffballTransformArmed(void* actor);

}  // namespace ue_wrap::food
