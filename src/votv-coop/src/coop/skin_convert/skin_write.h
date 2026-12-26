// coop/skin_convert/skin_write.h -- the fitted model as the bytes of a `.mvskin` (coop/skin_file/skin_file.h holds the
// layout). Private to coop/skin_convert.

#pragma once

#include "mdl_read.h"
#include "skin_atlas.h"
#include "skin_fit.h"
#include "skin_texture.h"

#include "coop/skin_file/skin_shape.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::skin_convert {

// Corners that are the same point, normal, place on the picture and picture are one point. Positions are rounded to
// 1/64 cm, a wholly clear triangle and one with no area left are dropped, and the winding is turned when the surface
// faces inward. `notes` gets its clear, hole and chrome counts, the last two of kept triangles alone. None and `out`
// filled; NoMesh when no triangle is left; Cancelled; or Check, with `check` Counts, when the file cannot number them.
// The caller's check judges the rest.
Refusal WriteSkin(const Model& model, const Fitted& fitted, const Atlas& atlas, const std::vector<HoleShare>& holes,
                  const std::string& title, bool adult, const std::atomic<bool>* cancel, Notes& notes,
                  coop::skin_file::Refusal& check, std::vector<uint8_t>& out);

}  // namespace coop::skin_convert
