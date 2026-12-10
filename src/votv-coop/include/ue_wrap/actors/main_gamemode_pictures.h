// ue_wrap/actors/main_gamemode_pictures.h -- the game mode's custom picture lists: the seven pairs of a texture array and a
// name array that mainGamemode_C::importAssets fills from the player's own picture folders (posters, rugs, flags and the
// four frame sizes), and the importAssets function itself.
//
// A piece keeps only an FName `filename` and finds its texture by that name in the list it reads: the name's index in the
// name array is the texture's index in the texture array, so the two arrays of one list are one list. importAssets
// CLEARS every list and refills it with new texture objects. This layer reads and appends; what to append and when is the
// caller's. Engine-wrapper layer (principle 7): no network, no coop state. Game thread only.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::main_gamemode_pictures {

// The seven lists, in the order the game builds them. The frame's list is chosen by its own `dim`: 0 = H, 1 = S, 2 = V, 3 = T.
enum class List : uint8_t { Posters, Rugs, Flags, PicsH, PicsS, PicsV, PicsT };
inline constexpr size_t kListCount = 7;

// A list is two arrays on the gamemode: the textures (`posters`, `rugs`, `flags`, `pics_H`, `pics_S`, `pics_v`, `pics_t`) and
// the names (`filenames_posters`, `filenames_rugs`, `filenames_flags`, `filenames_picsH`, `filenames_picsS`, `filenames_picsV`,
// `filenames_picsT`).

// The element counts of a list's two arrays, for a gamemode that is live. A list the game built holds as many names as
// textures. False when the gamemode or either array does not resolve.
struct Counts {
    int32_t textures = 0;
    int32_t names = 0;
};
bool CountsOf(List list, Counts& out);

// The index of `name` in the list's name array (the index of its texture too), or -1 when it is absent or the list does not
// resolve. Compares the FName's two ints, byte for byte.
int32_t FindName(List list, reflection::FName name);

// The texture the list holds under `name` (the texture at the name's index), or null when the list does not resolve, holds no
// such name or the pointer is not a live object. The list owns it: the caller keeps no pointer across ticks.
void* TextureOf(List list, reflection::FName name);

// `texture` and `name` onto the ends of the list's two arrays, so the index the game finds the name at is the texture's.
// The texture first, then the name. False, with the list untouched, when the list does not resolve, holds a different
// number of names than textures (a name found there would index the wrong texture), or `texture` is null. The
// caller keeps `texture` alive: the array holds a raw pointer the collector does not follow.
bool Append(List list, void* texture, reflection::FName name);

// The entry `name` names, texture and name both, off the list: the entries after it move down, so the two arrays stay one
// list. False, with the list untouched, when the list does not resolve, holds a different number of names than textures, or
// holds no such name. The array held a raw pointer the collector does not follow: the caller lets the texture go only after.
bool Remove(List list, reflection::FName name);

// The game mode's importAssets, as a fingerprint row: a watch on it (script_gate) sees the clear-and-refill on every route
// (the settings' refresh button, the BeginPlay chain).
const facts::Function& ImportAssetsRow();

}  // namespace ue_wrap::main_gamemode_pictures
