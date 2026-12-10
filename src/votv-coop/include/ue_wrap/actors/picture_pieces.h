// ue_wrap/actors/picture_pieces.h -- the game's custom-picture pieces: the six Blueprint classes that show a picture from the
// player's own files, each by an FName `filename` and its own paint function.
//
//   Poster      poster_C        the placed poster      setPoster   list `posters`, per-instance flag `Custom`
//   HeldPoster  prop_poster_C   the carried poster     settex      list `posters`, per-instance flag `custom`
//   Rug         rug_C           the placed rug         setSkin     list `rugs`,    per-instance flag `custom`
//   HeldRug     prop_rug_c_C    the carried rug        setSkin     list `rugs`,    per-instance flag `custom`
//   Flag        prop_flag_C     the flag               setTex      list `flags`
//   Frame       prop_picture_h_C  a picture frame      upd         the list of its own `dim` (0 H, 1 S, 2 V, 3 T)
//
// A piece keeps no texture: each paint finds `filename` in the game mode's name array and reads the texture at the same index
// of the texture array (ue_wrap/actors/main_gamemode_pictures), then sets it on its dynamic material's "tex" parameter. A
// descendant of a class is the same piece kind (poster_c_C is a Poster, prop_poster_c_C a HeldPoster). Each paint function is
// a fingerprint row: a script_gate watch on it sees every route that paints, the Blueprint-internal ones included.
// Engine-wrapper layer (principle 7): no network, no coop state. Game thread only.

#pragma once

#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::picture_pieces {

enum class Piece : uint8_t { Poster, HeldPoster, Rug, HeldRug, Flag, Frame };
inline constexpr size_t kPieceCount = 6;

// The paint function's fingerprint row: a Declared row on the class of the table above, so it matches that class's
// descendants too.
const facts::Function& PaintRow(Piece piece);

// The kind of a live object, descendants included. False for an object that is none of the six.
bool PieceOf(void* obj, Piece& out);
// The same for a class: it is one of the six or descends from one.
bool PieceOfClass(void* cls, Piece& out);

// The piece's `filename`. False when `obj` is not live or its class does not declare it.
bool ReadFilename(void* obj, reflection::FName& out);
bool WriteFilename(void* obj, reflection::FName name);

// The list the piece reads its picture from: its kind's list, a frame's by its own `dim`. False when the object is not live,
// a field does not resolve, or a frame's `dim` is outside 0..3.
bool ListOf(void* obj, Piece piece, main_gamemode_pictures::List& out);

// Whether the piece takes a picture from the lists at all. A poster's `Custom` and a rug's `custom` are the piece's own flag:
// false shows the game's built-in picture. A flag and a frame have none (the game's own rule, lib::isCustom, gates their
// paint): true. False too when the flag does not resolve.
bool TakesCustom(void* obj, Piece piece);

// The piece's paint function, called by the dispatch an instance of its class makes (poster_c_C declares no setPoster of its
// own, its base's runs). False when it does not resolve or did not run. Re-enters any watch on the row, as any paint does.
bool Paint(void* obj, Piece piece);

// The texture parameter "tex" of the piece's dynamic material (`dynmat`, which a piece's own paint makes on its first run):
// set to `texture`, null included (a null texture parameter shows nothing of the picture). False when the piece has no
// material yet or the engine call did not run.
bool WriteTexture(void* obj, void* texture);

// The texture parameter "tex" of the piece's dynamic material as it reads now, null when none is set. False when the piece has no
// material yet or the engine call did not run. Game thread.
bool ReadTexture(void* obj, void*& texture);

// The piece's DEFAULT texture: the value of "tex" in the PARENT of its dynamic material, as a fresh dynamic material made from
// that parent reads it (the piece's own material holds an override once it has painted). `texture` is null when the parent's
// default is none. False when the piece has no material or parent, or a call did not run. The default is of the piece's
// class, not of the instance. Game thread.
bool DefaultTexture(void* obj, void*& texture);

}  // namespace ue_wrap::picture_pieces
