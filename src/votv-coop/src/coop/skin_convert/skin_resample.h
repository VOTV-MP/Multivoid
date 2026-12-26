// coop/skin_convert/skin_resample.h -- a picture made smaller with a three-lobed Lanczos filter. Private to
// coop/skin_convert.

#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::skin_convert {

// `rgb` (three bytes a pixel) of `width` x `height` to `toWidth` x `toHeight`, neither larger than the source. The
// cancel flag is read once a row. False when cancelled.
bool Resample(const std::vector<uint8_t>& rgb, uint32_t width, uint32_t height, uint32_t toWidth, uint32_t toHeight,
              const std::atomic<bool>* cancel, std::vector<uint8_t>& out);

}  // namespace coop::skin_convert
