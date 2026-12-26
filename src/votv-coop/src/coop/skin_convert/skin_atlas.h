// coop/skin_convert/skin_atlas.h -- the model's pictures on one: packed, made smaller together until they fit, and
// written as a PNG. Private to coop/skin_convert.

#pragma once

#include "mdl_read.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::skin_convert {

// Where a texture lies on the atlas, without its border.
struct Slot {
    uint32_t x = 0, y = 0, width = 0, height = 0;
};

struct Atlas {
    uint32_t width = 0, height = 0;
    double factor = 1.0;        // the pictures' side length against the model's
    std::vector<Slot> slots;    // by texture number; empty for a texture no triangle uses
    std::vector<uint8_t> png;   // RGBA, every pixel opaque
};

// Every texture a triangle of the model uses. None, Cancelled, or NoMemory when the PNG could not be made.
Refusal BuildAtlas(const Model& model, const std::atomic<bool>* cancel, Atlas& out);

}  // namespace coop::skin_convert
