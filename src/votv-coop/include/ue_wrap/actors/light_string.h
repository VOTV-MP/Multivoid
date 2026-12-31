// ue_wrap/actors/light_string.h -- a hung string of lights (xmaslight_C), the shop's `xmaslights` once it is on a wall.
//
// The item in the hand (prop_xmaslights_C) spawns the string at the first click, adds a point to it at each click
// (`addLight`) and ends it at the right button (`finish`: `fin` set, the last cable dropped, the item spent). Until then
// the string follows the player who hangs it and is not saved. A finished string never changes: it is its save key, its
// points and `noLight`, which leaves its bulbs without a light of their own and which the game's save does not keep. The
// game has no switch for it. The use key's one action (`actionOptionIndex`, 7) pockets an item and ends the string.
// Engine-wrapper layer: no network, no coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::light_string {

inline constexpr uint8_t kRemoveAction = 7;

// Every string of this world, the ones still being hung among them.
void List(std::vector<void*>& out);
bool IsFinished(void* string);

// Its save key; `EnsureKey` has the game give it one first, as its save does.
std::wstring KeyOf(void* string);
std::wstring EnsureKey(void* string);
std::vector<FVector> Points(void* string);
bool HasNoLight(void* string);
int LightCount(void* string);

// A finished string of these points, by the game's own `addLight` and `finish`, as its load builds one. The class is loaded
// when this world has not yet. Null, and nothing left behind, when it did not come out finished.
void* Build(const std::wstring& key, bool noLight, const std::vector<FVector>& points);

}  // namespace ue_wrap::light_string
