// coop/skin_file/skin_body.h -- the rules of a skin file's body as a shape: how much surface it has, how far that lies
// from the bones that move it, and its outline from six sides. Private to coop/skin_file; coop::skin_file::Check calls
// it after the rules of the single points.

#pragma once

#include "coop/skin_file/skin_shape.h"

#include <cstdint>
#include <vector>

namespace coop::skin_file {

// `boneDistance` holds each point's distance to its bones in units of 1/64 cm, each bone by its weight. `shapeSeed` is
// the SHA-256 of the points' and triangles' bytes: the outline's sample points are drawn from it, so no file is aimed at
// them. Returns Surface, Lean, Work, Wall, NoBody or None, and writes what it counted.
Refusal JudgeBody(const std::vector<Point>& points, const std::vector<Triangle>& triangles,
                  const std::vector<int32_t>& boneDistance, const uint8_t shapeSeed[32], Measures& measures);

}  // namespace coop::skin_file
