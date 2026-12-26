// coop/skin_file/skin_file.h -- a player's skin as one file, `.mvskin` version 1, and its check. Little endian, no padding:
//
//   "MVSK", u16 version (1), u8 flags (bit 0: adult), u8 title length, the title (1..48 bytes of UTF-8),
//   u16 points, u16 triangles, u32 picture bytes,
//   a point of 16 bytes: i16 x y z (1/64 cm), i8 normal x y z, u8 bone A, u8 bone B, u8 weight of A, u16 u v,
//   a triangle of 6 bytes: u16 x 3, then the picture, a PNG.
//
// The space is the component space of the player's body in Dr. Kel's reference pose: z up from the floor, x sideways,
// y forward; a triangle's order is the engine's. A bone is a number of the table in skin_shape.h. The file's id is
// the SHA-256 of all its bytes.
//
// Check is pure, any thread, and answers the same on every PC: nothing live is read. It refuses a file whole, by the
// first rule it breaks, and repairs nothing. It keeps the PC safe from any bytes (no read outside them, bounded work and
// memory); of looks it refuses only an honest mistake and plain nonsense.

#pragma once

#include "coop/skin_file/skin_shape.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::skin_file {

struct Skin {
    std::array<uint8_t, 32> id{};
    bool adult = false;
    std::string title;
    std::vector<Point> points;
    std::vector<Triangle> triangles;
    std::vector<uint8_t> picture;   // the PNG's bytes
    Measures measures;
};

// None and `out` filled; otherwise the first rule broken, with `out` empty but for the measures.
Refusal Check(const uint8_t* data, size_t size, Skin& out);

// The title of a skin file's bytes replaced: the title and its length byte, nothing else. False, with `file` as it was,
// when it holds no whole title or the new one is empty or over 48 bytes. What the title may hold is Check's to judge.
bool Retitle(std::vector<uint8_t>& file, const std::string& title);

// The boot selftest, on a body made by a formula: it passes, the body with one thing wrong meets that rule's word, and
// the package and pak built of it on a made-up skeleton are byte for byte the reference ones. `Work` is left to the
// offline program: refusing by it walks millions of cells. Once per process.
bool RunSelftest();

}  // namespace coop::skin_file
