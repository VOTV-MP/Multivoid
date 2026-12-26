// coop/skin_convert/skin_texture.h -- one model picture at a time: its pixels as RGB, its holes filled, and what each
// triangle covers of them. Private to coop/skin_convert.

#pragma once

#include "mdl_read.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::skin_convert {

struct Pixels {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgb;    // three bytes a pixel, rows from the top
    std::vector<uint8_t> hole;   // 1 where the picture has a hole; empty when it has none
};

// The pixels of texture `index`, holes still as the palette has them.
void DecodeTexture(const Model& model, size_t index, Pixels& out);

// Gives each hole pixel the average colour of the solid pixels round it, ring by ring up to 64 rings; a pixel further in
// takes the average of all solid ones, a picture that is all holes turns black. False when cancelled.
bool FillHoles(Pixels& picture, const std::atomic<bool>* cancel);

// Per triangle, over the texels whose centre it covers (its corners' texels when it covers none).
struct HoleShare {
    bool any = false, all = false;
};

// One entry a face of the model. None, Cancelled, or Work when the triangles cover more than 16 M rows of masked
// pictures in all.
Refusal JudgeHoles(const Model& model, std::vector<HoleShare>& out, const std::atomic<bool>* cancel);

}  // namespace coop::skin_convert
