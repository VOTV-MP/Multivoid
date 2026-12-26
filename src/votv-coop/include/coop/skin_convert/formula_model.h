// coop/skin_convert/formula_model.h -- a `.mdl` made by a formula in memory: sixteen bones of the usual biped names, a
// box for each part, one masked picture. The model of the selftests and of the skin import drill; no byte of any real one.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::skin_convert {

struct FormulaModel {
    std::vector<uint8_t> model;
    std::vector<uint8_t> textures;   // the `<name>T.mdl` when the model was asked split, else empty
    // Where single fields lie in `model`, for breaking one of them.
    size_t boneOneParent = 0;        // the low byte of bone 1's parent
    size_t boneTwoPlaceTop = 0;      // the top byte of bone 2's first place number
    size_t thighLetter = 0;          // the 'T' of "Bip01 L Thigh"
    size_t spineLetter = 0;          // the 'S' of "Bip01 Spine"
    size_t pictureWidth = 0;         // the low byte of the picture's width; 0 when split
    size_t firstCornerPoint = 0;     // the low byte of the first triangle corner's point number
};

// With `split` the pictures and skin table go into `textures` and the model holds none.
FormulaModel MakeFormulaModel(bool split);

}  // namespace coop::skin_convert
