// coop/skin_convert/skin_fit.h -- a read model fitted onto the player's skeleton by its joints. Private to
// coop/skin_convert.

#pragma once

#include "mdl_read.h"
#include "mdl_roles.h"

#include <cstdint>
#include <vector>

namespace coop::skin_convert {

struct Fitted {
    std::vector<Vec3> points;        // component space, centimetres, one per model point
    std::vector<uint8_t> pointBone;  // the skin table's number, one per model point
    std::vector<Vec3> normals;       // component space, length 1 (or 0), one per model normal
    uint32_t unroledPoints = 0;
    double largestStretch = 0.0;
    bool feetShortened = false;
};

// None and `out` filled; a missing part's word, or Shape.
Refusal FitModel(const Model& model, const std::vector<Role>& roles, Fitted& out);

}  // namespace coop::skin_convert
